typedef unsigned int u32;
extern void* dlopen(const char*, int);
extern char* dlerror(void);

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

void cmain(long spval) {
    char buf[256]; int p = 0;
    void* h = dlopen("libframework-connectivity-jni.so", 2 /*RTLD_NOW*/);
    p = 0;
    if (h) {
        const char* ok = "[DLTEST] dlopen OK\n";
        for (int i = 0; ok[i]; i++) buf[p++] = ok[i];
    } else {
        const char* fail = "[DLTEST] dlopen FAIL: ";
        for (int i = 0; fail[i]; i++) buf[p++] = fail[i];
        char* e = dlerror();
        for (int i = 0; e && e[i] && p < 250; i++) buf[p++] = e[i];
    }
    buf[p++] = '\n'; buf[p] = 0;
    wr(2, buf, p);
    /* exit 0 */
    register long r0 __asm__("r0") = 0;
    register long r7 __asm__("r7") = 1;
    __asm__ volatile("svc #0" :: "r"(r0), "r"(r7));
    __builtin_unreachable();
}
__asm__(".global _start\n"
        "_start:\n"
        "  mov r0, sp\n"
        "  b cmain\n");
