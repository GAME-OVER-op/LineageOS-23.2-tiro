typedef unsigned long u64;
typedef long i64;
#define AF_UNIX 1
#define SOCK_STREAM 1
struct sa_un { unsigned short fam; char path[108]; };
static char** g_envp;

void* memcpy(void* d, const void* s, unsigned long n) {
    char* dd = (char*)d; const char* ss = (const char*)s;
    while (n--) *dd++ = *ss++;
    return d;
}
static long sys3(long n, long a, long b, long c) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8),"r"(x1),"r"(x2) : "memory","cc");
    return x0;
}
static void wr(const char* s, int n) { sys3(64, 2, (long)s, n); }

void cmain(long spval); /* the real entry: x0 = the initial sp */

void cmain(long spval) {
    long argc = *(long*)spval;
    char** argv = (char**)(spval + 8);
    char** envp = argv + argc + 1;
    g_envp = envp;
    long fd1 = sys3(198, AF_UNIX, SOCK_STREAM, 0);
    long fd2 = sys3(198, AF_UNIX, SOCK_STREAM, 0);
    if (fd1 < 0 || fd2 < 0) { wr("launcher: socket failed\n", 24); sys3(93, 1, 0, 0); }
    sys3(35, -100, (long)"/dev/socket/tango_zygote", 0);
    sys3(35, -100, (long)"/dev/socket/tango_usap", 0);
    struct sa_un a1; a1.fam = AF_UNIX;
    struct sa_un a2; a2.fam = AF_UNIX;
    const char* p1 = "/dev/socket/tango_zygote";
    const char* p2 = "/dev/socket/tango_usap";
    for (int i = 0; i < 108; i++) { a1.path[i] = 0; a2.path[i] = 0; }
    for (int i = 0; p1[i]; i++) a1.path[i] = p1[i];
    for (int i = 0; p2[i]; i++) a2.path[i] = p2[i];
    if (sys3(200, fd1, (long)&a1, 110) < 0) { wr("launcher: bind1 failed\n", 23); sys3(93, 2, 0, 0); }
    if (sys3(201, fd1, 8, 0) < 0) { wr("launcher: listen1 failed\n", 25); sys3(93, 3, 0, 0); }
    if (sys3(200, fd2, (long)&a2, 110) < 0) { wr("launcher: bind2 failed\n", 23); sys3(93, 4, 0, 0); }
    if (sys3(201, fd2, 8, 0) < 0) { wr("launcher: listen2 failed\n", 25); sys3(93, 5, 0, 0); }
    /* build new envp: inherited env + two socket vars */
    static char* newenv[256];
    static char v1[64]; static char v2[64];
    int n = 0;
    for (int i = 0; envp[i] && n < 240; i++) newenv[n++] = envp[i];
    {
        const char* k = "ANDROID_SOCKET_zygote_secondary=";
        char* s = v1; for (int i = 0; k[i]; i++) *s++ = k[i];
        long val = fd1; char d[12]; int dn = 0;
        if (val == 0) d[dn++] = '0';
        while (val) { d[dn++] = '0' + val % 10; val /= 10; }
        while (dn) *s++ = d[--dn];
        *s = 0;
    }
    {
        const char* k = "ANDROID_SOCKET_usap_pool_secondary=";
        char* s = v2; for (int i = 0; k[i]; i++) *s++ = k[i];
        long val = fd2; char d[12]; int dn = 0;
        if (val == 0) d[dn++] = '0';
        while (val) { d[dn++] = '0' + val % 10; val /= 10; }
        while (dn) *s++ = d[--dn];
        *s = 0;
    }
    newenv[n++] = v1;
    newenv[n++] = v2;
    /* LD_LIBRARY_PATH: the guest's java.library.path source AND the linker's default-ns override */
    static char v3[256];
    {
        const char* k = "LD_LIBRARY_PATH=";
        char* s = v3; for (int i = 0; k[i]; i++) *s++ = k[i];
        const char* paths = "/system/lib:/system_ext/lib:/apex/com.android.tethering/lib:/apex/com.android.conscrypt/lib";
        for (int i = 0; paths[i]; i++) *s++ = paths[i];
        *s = 0;
    }
    newenv[n++] = v3;
    newenv[n] = 0;
    char* argv2[] = { "/system_ext/bin/app_process32.real", "-Xzygote", "/system/bin",
                      "--zygote", "--socket-name=tango_test", "--abi-list=armeabi-v7a,armeabi", 0 };
    /* debug: env count + ANDROID_DATA presence */
    int ec = 0; int hasdata = 0;
    for (int i = 0; newenv[i]; i++) { char* q = newenv[i]; if (q[0]=='A' && q[1]=='N' && q[2]=='D') hasdata++; ec++; }
    {
        char dbg[48]; int p = 0;
        const char* pre = "[L] env=";
        for (int i = 0; pre[i]; i++) dbg[p++] = pre[i];
        int v = ec; char d[12]; int dn = 0;
        if (v == 0) d[dn++] = '0';
        while (v) { d[dn++] = '0' + v % 10; v /= 10; }
        while (dn) dbg[p++] = d[--dn];
        const char* mid = " ANDROID_DATA=";
        for (int i = 0; mid[i]; i++) dbg[p++] = mid[i];
        dbg[p++] = '0' + hasdata;
        const char* mid2 = " LD=";
        for (int i = 0; mid2[i]; i++) dbg[p++] = mid2[i];
        int hld = 0;
        for (int i = 0; newenv[i]; i++) { char* q = newenv[i]; if (q[0]=='L' && q[1]=='D' && q[2]=='_' && q[3]=='L') { hld++; for (int j = 0; newenv[i][j] && j < 40; j++) { if (p < 40) dbg[p++] = newenv[i][j]; } break; } }
        dbg[p++] = '\n'; dbg[p] = 0;
        wr(dbg, p);
    }
    long rc = sys3(221, (long)argv2[0], (long)argv2, (long)newenv);
    {
        char eb[32]; int p = 0;
        const char* pre = "[L] exec=";
        for (int i = 0; pre[i]; i++) eb[p++] = pre[i];
        long e = (rc < 0) ? -rc : 0; char d[12]; int dn = 0;
        if (e == 0) d[dn++] = '0';
        while (e) { d[dn++] = '0' + e % 10; e /= 10; }
        while (dn) eb[p++] = d[--dn];
        eb[p++] = '\n'; eb[p] = 0;
        wr(eb, p);
    }
    wr("launcher: execve failed\n", 24);
    sys3(93, 4, 0, 0);
}

/* raw entry: x0 = the initial sp, jump to the C body */
__asm__(".global _start\n"
        "_start:\n"
        "  mov x0, sp\n"
        "  b cmain\n");
