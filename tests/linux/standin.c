// sh build.sh linux test-start / test-deps: a stand-in for a port's Linux binary (it goes to <test>/bin/standin, so the
// core takes <test> for the game folder). A PIE with guest functions `u64 f_<guest>(Ctx*)` (context in rdi, as the
// ports' lifted code) in its .symtab, a static constructor of its own (stage 0 and the mods must run before it) and
// main, which calls the hooked function, starts a child process with the environment it has now (as the port starts
// its crash helper) and waits a little, so a mod's late Hook (from a thread of its own) is tried while it runs.
// standin_ctor_ran is exported (-rdynamic) for the test mod to read.
#define _GNU_SOURCE
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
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

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    Ctx c = {{1, 2, 3, 4}};
    uint64_t r = f_80001000(&c);
    printf("[exe] main: f_80001000 returned %llu (unhooked: 50)\n", (unsigned long long)r);
    fflush(stdout);
    char* child[] = {(char*)"sh", (char*)"-c", (char*)"echo \"[child] LD_PRELOAD=${LD_PRELOAD:-unset}\"", NULL};
    pid_t pid;
    if (posix_spawnp(&pid, "sh", NULL, NULL, child, environ) == 0) waitpid(pid, NULL, 0);
    usleep(400000);
    return 0;
}
