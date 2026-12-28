typedef unsigned long u64;
static void wr(int fd, const char* s, int len) {
    register long r0 __asm__("r0") = fd;
    register long r1 __asm__("r1") = (long)s;
    register long r2 __asm__("r2") = len;
    register long r7 __asm__("r7") = 4;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
}
extern void* dlopen(const char*, int);
extern char* dlerror(void);

static int slen(const char* s) { int n = 0; while (s[n]) n++; return n; }

void* android_dlopen_ext(const char* filename, int flags, const void* extinfo) __attribute__((visibility("default")));
__attribute__((constructor)) static void ipi_init(void) {
    wr(2, "[IPI] android_dlopen_ext interposer loaded\n", 43);
}

void* android_dlopen_ext(const char* filename, int flags, const void* extinfo) {
    wr(2, "[IPI] call\n", 11);
    if (filename && filename[0] != '/') {
        /* no directory component: hunt candidate dirs with full paths */
        static const char* dirs[] = {
            "/system/lib/", "/system_ext/lib/", "/apex/com.android.tethering/lib/",
            "/apex/com.android.conscrypt/lib/", "/apex/com.android.art/lib/",
            "/odm/lib/", "/vendor/lib/",
            0
        };
        char pathbuf[256];
        for (int d = 0; dirs[d]; d++) {
            const char* dir = dirs[d];
            int n = slen(dir);
            for (int i = 0; i < n && i < 200; i++) pathbuf[i] = dir[i];
            for (int i = 0; filename[i] && n + i < 250; i++) pathbuf[n + i] = filename[i];
            pathbuf[n + slen(filename)] = 0;
            void* h = dlopen(pathbuf, flags);
            if (h) return h;
        }
        /* all candidates failed: fall through to the plain dlopen for a proper dlerror */
    }
    return dlopen(filename, flags);
}
