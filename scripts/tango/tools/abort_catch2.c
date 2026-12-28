typedef unsigned int u32;
static void wr(int fd, const char* s, int len) {
    register long r0 __asm__("r0") = fd;
    register long r1 __asm__("r1") = (long)s;
    register long r2 __asm__("r2") = len;
    register long r7 __asm__("r7") = 4;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
}
static void hex8(char* out, u32 v) {
    const char* h = "0123456789abcdef";
    for (int i = 0; i < 8; i++) out[i] = h[(v >> (28 - i*4)) & 0xf];
}
/* forward: the real android_set_abort_message in libc (resolved weakly) */
void android_set_abort_message(const char* msg) __attribute__((visibility("default")));
void android_set_abort_message(const char* msg) {
    char hdr[32];
    hdr[0]='[';hdr[1]='A';hdr[2]='M';hdr[3]='S';hdr[4]='G';hdr[5]=']';hdr[6]=' ';
    wr(2, hdr, 7);
    int n = 0; const char* p = msg;
    while (p && p[n] && n < 1200) n++;
    if (p) wr(2, p, n);
    wr(2, "\n", 1);
    /* NOTE: real libc implementation (memfd store) is skipped; message goes to stderr only.
       debuggerd would print nothing, but we already capture everything ourselves. */
}
__attribute__((visibility("default"))) void abort(void) {
    void* lr = __builtin_return_address(0);
    char buf[40];
    buf[0]='[';buf[1]='A';buf[2]='B';buf[3]='R';buf[4]='T';buf[5]='-';buf[6]='C';buf[7]='A';buf[8]='T';buf[9]='C';buf[10]='H';buf[11]=']';buf[12]=' ';buf[13]='l';buf[14]='r';buf[15]='=';
    hex8(buf+16, (u32)lr);
    buf[24]='\n';
    wr(2, buf, 25);
    for (;;) {
        register long r0 __asm__("r0") = 0;
        register long r7 __asm__("r7") = 34;
        __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7) : "memory");
    }
    __builtin_unreachable();
}
