#include "native_abi.h"
#include <stdint.h>
typedef unsigned long usize;
typedef struct {
    uint32_t type;
    uint16_t code, modifiers;
    int32_t x, y;
    uint8_t pressed, repeat, buttons;
    char character;
} event_t;
_Static_assert(sizeof(event_t) == 20, "input ABI");
static inline long call(long n, long a, long b, long c) {
    register long rax __asm__("rax") = n;
    __asm__ volatile("int $0x80" : "+a"(rax) : "D"(a), "S"(b), "d"(c) : "memory", "cc");
    return rax;
}
static inline long get(long k, long rights) { return call(JOSH_SYS_HANDLE_GET,k,rights,0); }
static inline long close_token(long h) { return call(JOSH_SYS_HANDLE_CLOSE,h,0,0); }
static inline usize len(const char *s) { usize n=0; while(s[n]) ++n; return n; }
static inline long output(long h, const char *s, usize n) { return call(JOSH_SYS_CONSOLE_WRITE,h,(long)s,n); }
static inline void say(long h,const char *s) { (void)output(h,s,len(s)); }
static inline int eq(const char *a,const char *b) { while(*a && *a==*b){++a;++b;} return *a==*b; }
static inline int begins(const char *a,const char *b) { while(*b) if(*a++!=*b++)return 0; return 1; }
static inline long wait_for(long pid, uint64_t *status) { return call(JOSH_SYS_WAIT,pid,(long)status,0); }
static inline long spawn(long program,long id) { return call(JOSH_SYS_SPAWN,program,id,0); }
static inline long open_file(long dir,const char *name,long flags) { return call(JOSH_SYS_FILE_OPEN,dir,(long)name,flags); }
static inline void status_line(long out,uint64_t status) {
    char b[22]; int i=21; b[i--]='\n';
    do { b[i--]=(char)('0'+status%10); status/=10; } while(status);
    say(out,"exit "); (void)output(out,b+i+1,21-i);
}

#if defined(APP_INIT)
long native_main(void) {
    long out=get(JOSH_KIND_CONSOLE,JOSH_RIGHT_WRITE);
    long input=get(JOSH_KIND_INPUT,JOSH_RIGHT_READ);
    long program=get(JOSH_KIND_PROGRAM,JOSH_RIGHT_EXEC);
    if(out<0 || input<0 || program<0 || call(JOSH_SYS_ABI,0,0,0)!=5) return 1;
    say(out,"JoshOS native init\n");
    event_t event;
    if(call(JOSH_SYS_INPUT_WAIT,input,(long)&event,2)==0)
        say(out,"JOSHOS_NATIVE_INPUT_TIMEOUT_OK\n");
    for(int attempt=0;attempt<3;++attempt) {
        long shell=spawn(program,JOSH_PROGRAM_SHELL);
        uint64_t code=0;
        if(shell<0 || wait_for(shell,&code)<0) return 2;
        if(code==0) { say(out,"JoshOS native init complete\n"); return 0; }
        say(out,"JoshOS init restarting shell\n");
    }
    return 3;
}
#elif defined(APP_HELLO)
long native_main(void) {
    long out=get(JOSH_KIND_CONSOLE,JOSH_RIGHT_WRITE);
    if(out<0 || get(JOSH_KIND_WORKSPACE,JOSH_RIGHT_READ)!=JOSH_ERR_DENIED ||
        get(JOSH_KIND_PROGRAM,JOSH_RIGHT_EXEC)!=JOSH_ERR_DENIED) return 99;
    say(out,"Hello from a separate native process\n");
    return 0;
}
#elif defined(APP_FAIL)
long native_main(void) {
    long out=get(JOSH_KIND_CONSOLE,JOSH_RIGHT_WRITE);
    if(out<0) return 99;
    say(out,"Native child returning failure\n");
    return 7;
}
#elif defined(APP_SHELL)
static int probe(long out,long dir,long program) {
    uint64_t status;
    if(wait_for(1,&status)!=JOSH_ERR_DENIED ||
       spawn(program,999)!=JOSH_ERR_NOT_FOUND ||
       open_file(dir,"../kernel",JOSH_OPEN_READ)!=JOSH_ERR_INVALID ||
       open_file(dir,(const char*)1,JOSH_OPEN_READ)!=JOSH_ERR_INVALID) return 0;
    long restricted=call(JOSH_SYS_HANDLE_DUP,dir,JOSH_RIGHT_READ,0);
    if(restricted<0 || open_file(restricted,"note",JOSH_OPEN_WRITE)!=JOSH_ERR_DENIED ||
       call(JOSH_SYS_HANDLE_DUP,restricted,JOSH_RIGHT_WRITE,0)!=JOSH_ERR_DENIED ||
       close_token(restricted)!=0 ||
       open_file(restricted,"note",JOSH_OPEN_READ)!=JOSH_ERR_DENIED) return 0;
    long f=open_file(dir,"note",JOSH_OPEN_READ);
    if(f<0) return 0;
    long dup=call(JOSH_SYS_HANDLE_DUP,f,JOSH_RIGHT_READ,0);
    char bytes[64];
    if(dup<0 || close_token(f)!=0 ||
       call(JOSH_SYS_FILE_READ,f,(long)bytes,sizeof(bytes))!=JOSH_ERR_DENIED ||
       call(JOSH_SYS_FILE_WRITE,dup,(long)"x",1)!=JOSH_ERR_DENIED ||
       call(JOSH_SYS_FILE_READ,dup,1,1)!=JOSH_ERR_INVALID ||
       call(JOSH_SYS_FILE_READ,dup,(long)bytes,sizeof(bytes))<=0 ||
       close_token(dup)!=0) return 0;
    say(out,"JOSHOS_NATIVE_AUTHORITY_NEGATIVE_OK\n");
    return 1;
}
long native_main(void) {
    long out=get(JOSH_KIND_CONSOLE,JOSH_RIGHT_WRITE), input=get(JOSH_KIND_INPUT,JOSH_RIGHT_READ);
    long dir=get(JOSH_KIND_WORKSPACE,JOSH_RIGHT_READ|JOSH_RIGHT_WRITE);
    long program=get(JOSH_KIND_PROGRAM,JOSH_RIGHT_EXEC);
    if(out<0||input<0||dir<0||program<0) return 1;
    say(out,"Josh shell: help, write NAME TEXT, read NAME, run hello, run fail, probe, restart, exit\n");
    char line[128];
    for(;;) {
        usize n=0;
        say(out,"josh> ");
        for(;;) {
            event_t e;
            long result=call(JOSH_SYS_INPUT_WAIT,input,(long)&e,JOSH_INPUT_MAX_TICKS);
            if(result<0) return 2;
            if(!result || e.type!=1 || !e.pressed || !e.character) continue;
            char ch=e.character;
            if(ch=='\n'||ch=='\r'){say(out,"\n");break;}
            if(ch=='\b'||ch==127){if(n){--n;say(out,"\b \b");}continue;}
            if(ch>=32&&ch<=126&&n<sizeof(line)-1){line[n++]=ch;(void)output(out,&ch,1);}
        }
        line[n]=0;
        if(eq(line,"exit")) return 0;
        if(eq(line,"restart")) return 9;
        if(eq(line,"help")) {say(out,"write NAME TEXT | read NAME | run hello | run fail | probe | restart | exit\n");continue;}
        if(eq(line,"probe")) {if(!probe(out,dir,program))say(out,"authority test failed\n");continue;}
        if(begins(line,"write ")) {
            char *name=line+6,*value=name;while(*value&&*value!=' ')++value;
            if(!*value){say(out,"usage: write NAME TEXT\n");continue;}
            *value++=0;
            long f=open_file(dir,name,JOSH_OPEN_WRITE|JOSH_OPEN_CREATE|JOSH_OPEN_TRUNC);
            if(f<0){say(out,"open failed\n");continue;}
            long count=call(JOSH_SYS_FILE_WRITE,f,(long)value,len(value));
            long closed=close_token(f);
            say(out,count==(long)len(value)&&closed==0?"saved\n":"write failed\n");continue;
        }
        if(begins(line,"read ")) {
            char bytes[JOSH_IO_MAX];
            long f=open_file(dir,line+5,JOSH_OPEN_READ);
            if(f<0){say(out,"open failed\n");continue;}
            long count=call(JOSH_SYS_FILE_READ,f,(long)bytes,sizeof(bytes));
            (void)close_token(f);
            if(count>=0){say(out,"file: ");(void)output(out,bytes,(usize)count);say(out,"\n");}
            else say(out,"read failed\n");
            continue;
        }
        if(begins(line,"run ")) {
            long id=eq(line+4,"hello")?JOSH_PROGRAM_HELLO:eq(line+4,"fail")?JOSH_PROGRAM_FAIL:0;
            long child=spawn(program,id);uint64_t status=0;
            if(child<0||wait_for(child,&status)<0)say(out,"launch failed\n");
            else status_line(out,status);
            continue;
        }
        if(n)say(out,"unknown command\n");
    }
}
#elif defined(APP_TILE_A) || defined(APP_TILE_B)
long native_main(void) {
    long parent=call(JOSH_SYS_PARENT,0,0,0);
    if(parent<=0 || get(JOSH_KIND_DISPLAY,JOSH_RIGHT_WRITE)!=JOSH_ERR_DENIED ||
       get(JOSH_KIND_INPUT,JOSH_RIGHT_READ)!=JOSH_ERR_DENIED) return 1;
    char invalid='x';
    if(call(JOSH_SYS_IPC_SEND,1,(long)&invalid,1)!=JOSH_ERR_DENIED) return 2;
    int changed=0;
    for(;;) {
        uint32_t pixels[64];
#if defined(APP_TILE_A)
        uint32_t base=changed?0xf7a34cu:0xc45655u;
#else
        uint32_t base=changed?0x36cba0u:0x4668d5u;
#endif
        for(unsigned i=0;i<64;++i) pixels[i]=((i/8+i%8)&1)?(base ^ 0x101010u):base;
        if(call(JOSH_SYS_IPC_SEND,parent,(long)pixels,sizeof(pixels))!=sizeof(pixels))return 3;
        for(;;) {
            josh_ipc_packet_t p;
            long count=call(JOSH_SYS_IPC_RECV,(long)&p,JOSH_INPUT_MAX_TICKS,0);
            if(count<0)return 4;
            if(!count)continue;
            if(count!=1||p.sender!=(uint64_t)parent)return 5;
            if(p.bytes[0]=='q')return 0;
            if(p.bytes[0]=='x'){changed=!changed;break;}
        }
    }
}
#elif defined(APP_COMPOSITOR)
typedef struct { long pid; uint32_t x,y; uint32_t pixels[64]; int ready; } window_t;
static int rect(long display,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t rgb) {
    josh_display_rect_t r={x,y,w,h,rgb};
    return call(JOSH_SYS_DISPLAY_RECT,display,(long)&r,0)==0;
}
static int render(long display,uint32_t sw,uint32_t sh,window_t windows[2],unsigned focus) {
    if(!rect(display,0,0,sw,sh,0x101826u)||!rect(display,0,0,sw,32,0x28364fu))return 0;
    for(unsigned i=0;i<2;++i) {
        window_t *v=&windows[i];
        if(v->pid<=0||!v->ready)continue;
        if(!rect(display,v->x,v->y,192,192,i==focus?0x91d5ffu:0x43536bu)||
           !rect(display,v->x+3,v->y+3,186,186,0x26344bu)||
           !rect(display,v->x+5,v->y+5,182,26,i==0?0x753e46u:0x394d8fu))return 0;
        josh_display_tile_t tile;
        tile.x=v->x+20;tile.y=v->y+40;tile.scale=16;
        for(unsigned j=0;j<64;++j)tile.pixels[j]=v->pixels[j];
        if(call(JOSH_SYS_DISPLAY_TILE,display,(long)&tile,0)!=0)return 0;
    }
    return 1;
}
static int receive(window_t windows[2],long expected) {
    josh_ipc_packet_t p;
    long n=call(JOSH_SYS_IPC_RECV,(long)&p,200,0);
    if(n!=256 || p.length!=256 || p.reserved!=0 || (expected>0 && p.sender!=(uint64_t)expected))return 0;
    for(unsigned i=0;i<2;++i)if(windows[i].pid>0 && p.sender==(uint64_t)windows[i].pid){
        for(unsigned j=0;j<64;++j){
            unsigned q=j*4;
            windows[i].pixels[j]=(uint32_t)p.bytes[q] | ((uint32_t)p.bytes[q+1]<<8) |
                ((uint32_t)p.bytes[q+2]<<16) | ((uint32_t)p.bytes[q+3]<<24);
        }
        windows[i].ready=1;
        return 1;
    }
    return 0;
}
static int close_window(window_t *v) {
    if(v->pid<=0)return 1;
    char ch='q';uint64_t status;
    if(call(JOSH_SYS_IPC_SEND,v->pid,(long)&ch,1)!=1||wait_for(v->pid,&status)!=0||status!=0)return 0;
    v->pid=0;v->ready=0;return 1;
}
long native_main(void) {
    long out=get(JOSH_KIND_CONSOLE,JOSH_RIGHT_WRITE),input=get(JOSH_KIND_INPUT,JOSH_RIGHT_READ);
    long program=get(JOSH_KIND_PROGRAM,JOSH_RIGHT_EXEC),display=get(JOSH_KIND_DISPLAY,JOSH_RIGHT_WRITE|JOSH_RIGHT_QUERY);
    if(out<0||input<0||program<0||display<0)return 1;
    uint64_t dims=(uint64_t)call(JOSH_SYS_DISPLAY_INFO,display,0,0);
    uint32_t sw=(uint32_t)(dims>>32),sh=(uint32_t)dims;
    if(sw<600||sh<360||sw>4096||sh>4096)return 2;
    josh_display_rect_t invalid={sw,0,1,1,0};
    if(call(JOSH_SYS_DISPLAY_RECT,display,(long)&invalid,0)!=JOSH_ERR_INVALID ||
       call(JOSH_SYS_DISPLAY_RECT,program,(long)&invalid,0)!=JOSH_ERR_DENIED ||
       call(JOSH_SYS_DISPLAY_RECT,display,1,0)!=JOSH_ERR_INVALID)return 3;
    window_t windows[2];
    windows[0].x=40;windows[0].y=64;windows[0].ready=0;
    windows[1].x=288;windows[1].y=64;windows[1].ready=0;
    windows[0].pid=spawn(program,JOSH_PROGRAM_TILE_A);
    windows[1].pid=spawn(program,JOSH_PROGRAM_TILE_B);
    if(windows[0].pid<0||windows[1].pid<0||windows[0].pid==windows[1].pid||
       !receive(windows,0)||!receive(windows,0)||!windows[0].ready||!windows[1].ready)return 4;
    unsigned focus=0;
    if(!render(display,sw,sh,windows,focus))return 5;
    say(out,"JOSHOS_NATIVE_TWO_WINDOWS_READY\n");
    for(;;) {
        event_t event;
        long result=call(JOSH_SYS_INPUT_WAIT,input,(long)&event,JOSH_INPUT_MAX_TICKS);
        if(result<0)return 6;
        if(!result||event.type!=1||!event.pressed||!event.character)continue;
        char ch=event.character;
        window_t *v=&windows[focus];
        if(ch=='e'){
            if(!close_window(&windows[0])||!close_window(&windows[1]))return 7;
            if(!render(display,sw,sh,windows,0))return 8;
            return 0;
        }
        if(ch=='\t'&&windows[1-focus].pid>0){
            focus=1-focus;
            if(!render(display,sw,sh,windows,focus))return 9;
            say(out,focus?"JOSHOS_WINDOW_FOCUS_B\n":"JOSHOS_WINDOW_FOCUS_A\n");
        } else if(ch=='d'&&v->pid>0&&v->x+232<=sw){
            v->x+=40;
            if(!render(display,sw,sh,windows,focus))return 10;
            say(out,"JOSHOS_WINDOW_MOVED\n");
        } else if(ch=='x'&&v->pid>0){
            if(call(JOSH_SYS_IPC_SEND,v->pid,(long)&ch,1)!=1||!receive(windows,v->pid)||
               !render(display,sw,sh,windows,focus))return 11;
            say(out,focus?"JOSHOS_WINDOW_B_UPDATED\n":"JOSHOS_WINDOW_A_UPDATED\n");
        } else if(ch=='q'&&v->pid>0){
            if(!close_window(v))return 12;
            if(windows[1-focus].pid>0)focus=1-focus;
            if(!render(display,sw,sh,windows,focus))return 13;
            say(out,"JOSHOS_WINDOW_DISCONNECTED\n");
        }
    }
}
#else
#error choose native application
#endif
