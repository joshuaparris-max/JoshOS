#!/usr/bin/env python3
"""Verify actual QEMU framebuffer pixels from two independent client ELFs."""
import os
import socket
import subprocess
import sys
import time
from pathlib import Path
from qemu_keyboard_smoke import connect_monitor, read_log
from qemu_native_session_smoke import wait_new

BG = (16,24,38)
A = (196,86,85)
B = (70,104,213)
A_CHANGED = (247,163,76)
B_CHANGED = (54,203,160)
FOCUS = (145,213,255)

def ppm_pixel(path, x, y):
    with open(path,"rb") as f:
        if f.readline().strip()!=b"P6": raise ValueError("not P6")
        tokens=[]
        while len(tokens)<3:
            line=f.readline()
            if not line: raise ValueError("incomplete header")
            tokens.extend(line.split(b"#",1)[0].split())
        w,h,maximum=map(int,tokens)
        if maximum!=255 or x>=w or y>=h: raise ValueError("bad framebuffer")
        pixels=f.read()
        if len(pixels)!=w*h*3: raise ValueError("incomplete framebuffer")
        p=(y*w+x)*3
        return tuple(pixels[p:p+3])

def screenshot(monitor, name, points):
    path=Path("native-desktop-evidence",name+".ppm").resolve()
    path.unlink(missing_ok=True)
    monitor.sendall(f"screendump {path}\n".encode())
    deadline=time.monotonic()+5
    error=None
    while time.monotonic()<deadline:
        try:
            for x,y,expected in points:
                actual=ppm_pixel(path,x,y)
                if any(abs(a-b)>2 for a,b in zip(actual,expected)):
                    raise ValueError(f"{name}: ({x},{y}) {actual} != {expected}")
            return
        except (OSError,ValueError) as exc:
            error=exc
            time.sleep(.05)
    raise RuntimeError(error)

def main():
    if len(sys.argv)!=2:return 2
    iso=os.path.abspath(sys.argv[1]);log=os.path.abspath("native-desktop-smoke.log")
    sock=os.path.abspath("native-desktop-smoke.monitor")
    Path(log).unlink(missing_ok=True);Path(sock).unlink(missing_ok=True)
    Path("native-desktop-evidence").mkdir(exist_ok=True)
    command=["qemu-system-x86_64","-M","q35","-smp","2","-m","256M","-cdrom",iso,
             "-nic","user,model=e1000","-display","none","-serial",f"file:{log}",
             "-monitor",f"unix:{sock},server=on,wait=off","-no-reboot"]
    process=subprocess.Popen(command);monitor=None
    try:
        offset=wait_new(log,"JOSHOS_NATIVE_TWO_WINDOWS_READY",0,process,20)
        monitor=connect_monitor(sock,process,3)
        try:monitor.recv(4096)
        except socket.timeout:pass
        screenshot(monitor,"01-independent-buffers",[(60,104,A),(308,104,B),(40,64,FOCUS)])
        def key(k,marker):
            nonlocal offset
            monitor.sendall(f"sendkey {k} 30\n".encode())
            offset=wait_new(log,marker,offset,process)
            time.sleep(.1)
        key("tab","JOSHOS_WINDOW_FOCUS_B")
        screenshot(monitor,"02-focus-b",[(288,64,FOCUS),(60,104,A),(308,104,B)])
        key("x","JOSHOS_WINDOW_B_UPDATED")
        screenshot(monitor,"03-only-b-changed",[(60,104,A),(308,104,B_CHANGED)])
        key("d","JOSHOS_WINDOW_MOVED")
        screenshot(monitor,"04-b-moved",[(308,104,BG),(348,104,B_CHANGED),(60,104,A)])
        key("q","JOSHOS_WINDOW_DISCONNECTED")
        screenshot(monitor,"05-b-disconnected",[(348,104,BG),(60,104,A),(40,64,FOCUS)])
        key("x","JOSHOS_WINDOW_A_UPDATED")
        screenshot(monitor,"06-a-remains-interactive",[(60,104,A_CHANGED),(348,104,BG)])
        key("e","JOSHOS_NATIVE_DESKTOP_EXIT_OK")
        content=read_log(log)
        if "JOSHOS_PANIC_EXCEPTION" in content or "JOSHOS_ERROR_NATIVE_DESKTOP" in content:
            raise RuntimeError("kernel or compositor fault")
        print(content)
        print("Native compositor actual framebuffer, IPC, focus, move and disconnect acceptance passed.")
        return 0
    except Exception as exc:
        print(exc,file=sys.stderr);print(read_log(log),file=sys.stderr);return 1
    finally:
        if monitor:
            try:monitor.sendall(b"quit\n")
            except OSError:pass
            monitor.close()
        try:process.wait(timeout=2)
        except subprocess.TimeoutExpired:
            process.terminate()
            try:process.wait(timeout=2)
            except subprocess.TimeoutExpired:process.kill();process.wait()
        Path(sock).unlink(missing_ok=True)
if __name__=="__main__":raise SystemExit(main())
