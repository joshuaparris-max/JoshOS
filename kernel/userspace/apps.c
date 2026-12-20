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
    if(out<0 || input<0 || program<0 || call(JOSH_SYS_ABI,0,0,0)!=3) return 1;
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
#else
#error choose native application
#endif
