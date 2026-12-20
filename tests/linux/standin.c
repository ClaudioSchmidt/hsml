// sh build.sh linux test-start / test-deps: a stand-in for a port's Linux binary (it goes to <test>/bin/standin, so the
// core takes <test> for the game folder). A PIE with guest functions `u64 f_<guest>(Ctx*)` (context in rdi, as the
// ports' lifted code) in its .symtab, a static constructor of its own (stage 0 and the mods must run before it) and
// main, which calls the hooked function, starts a child process with the environment it has now (as the port starts
// its crash helper) and waits a little, so a mod's late Hook (from a thread of its own) is tried while it runs.
// standin_ctor_ran is exported (-rdynamic) for the test mod to read.
#define _GNU_SOURCE
#include <pthread.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
typedef struct { uint64_t x[31]; } Ctx;
int standin_ctor_ran;
__attribute__((constructor)) static void exe_ctor(void) { standin_ctor_ran = 1; }

__attribute__((noinline, used)) uint64_t f_80001000(Ctx* c) {   // a guest function: reads and writes the context
    uint64_t s = 0;
    for (int i = 0; i < 4; i++) s += c->x[i] * (uint64_t)(i + 3);
    c->x[0] = s;
    return s;
}
__attribute__((noinline, used)) uint64_t f_80001100(Ctx* c) { return c->x[0] + 7; }   // (a second one, not hooked)

// Added for the .dll mods' API bridge (sh build.sh linux test-pe): a guest function with real arguments, host functions
// with 8 and 4 integer arguments (HostSym, HookHost), a data symbol and a data pointer to a guest function (HostSym of
// data must come back as the plain address; HostOf must too). noipa: nothing is folded into main, so a hook is seen.
__attribute__((noipa, used)) uint64_t f_80001200(Ctx* c, uint64_t a, uint64_t b, uint64_t d) { return a + 10 * b + 100 * d + 1000 * c->x[0]; }
__attribute__((noipa, used)) uint64_t hos_sum8(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h) {
    return a * 1 + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + h * 8;   // (weighted: a swapped argument changes it)
}
__attribute__((noipa, used)) uint64_t hos_scale(uint64_t a, uint64_t b, uint64_t c, uint64_t d) { return a * 1000 + b * 100 + c * 10 + d; }
// What a port's a64_lookup does: the host function for a guest address, 0 for one it has none for (a System V pointer).
__attribute__((noipa, used)) void* a64_lookup(uint64_t guest) { return guest == 0x80001100 ? (void*)f_80001100 : NULL; }
int hos_data = 0x5a5a;
void* hos_addr_f1000 = (void*)f_80001000;

// With STANDIN_THREAD=1 main starts a second thread that calls f_80001000 twice (static TLS test of the .dll mods: the
// thread's first entry into a DLL's detour is where its thread-attach callbacks run, the second must not run them again).
static void* second_thread(void* arg) {
    (void)arg;
    uint64_t r[2];
    for (int i = 0; i < 2; i++) { Ctx c = {{1, 2, 3, 4}}; r[i] = f_80001000(&c); }
    printf("[exe] thread: f_80001000 returned %llu, then %llu\n", (unsigned long long)r[0], (unsigned long long)r[1]);
    fflush(stdout);
    return NULL;
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    Ctx c = {{1, 2, 3, 4}};
    uint64_t r = f_80001000(&c);
    printf("[exe] main: f_80001000 returned %llu (unhooked: 50)\n", (unsigned long long)r);
    {
        Ctx c2 = {{1}};
        volatile uint64_t v[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        printf("[exe] main: f_80001200 returned %llu (unhooked: 1432)\n", (unsigned long long)f_80001200(&c2, v[1], v[2], v[3]));
        Ctx c3 = {{5}};
        printf("[exe] main: f_80001100 returned %llu (unhooked: 12)\n", (unsigned long long)f_80001100(&c3));
        printf("[exe] main: hos_sum8 returned %llu (unhooked: 204)\n", (unsigned long long)hos_sum8(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]));
        printf("[exe] main: hos_scale returned %llu (unhooked: 1234)\n", (unsigned long long)hos_scale(v[0], v[1], v[2], v[3]));
    }
    fflush(stdout);
    if (getenv("STANDIN_THREAD")) {
        pthread_t th;
        if (pthread_create(&th, NULL, second_thread, NULL) == 0) pthread_join(th, NULL);
    }
    char* child[] = {(char*)"sh", (char*)"-c", (char*)"echo \"[child] LD_PRELOAD=${LD_PRELOAD:-unset}\"", NULL};
    pid_t pid;
    if (posix_spawnp(&pid, "sh", NULL, NULL, child, environ) == 0) waitpid(pid, NULL, 0);
    usleep(400000);
    return 0;
}
