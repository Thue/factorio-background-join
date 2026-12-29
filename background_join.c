// Factorio 2.1 (Linux): when a player joins, save the map for them in the background instead of pausing the game for everyone.
// Used with LD_PRELOAD, see README.md. How the game does it, and what is changed here:
//
//   ServerMultiplayerManager::applySynchronizerActions   somebody waits for the map: ParallelScenarioSaver::save() starts a thread that
//                                                        saves, and the state InGameSavingMap stops the game  -> start_save(), pass_end()
//   ParallelScenarioSaver::doSave (the thread)           saves, then calculates the checksum of the file      -> thread_save(): waits for a
//                                                        fork()ed copy of the game, which saves the map as it was
//   ServerMultiplayerManager::updateInternal             when that is ready, tells the player "the map is of tick X"  -> poll_save(),
//                                                        fix_action(): the tick, and the events and commands of the mods, as they were at the fork
//
// The player's game has collected all inputs since it connected, drops those before tick X, and catches up as after any download.
// Who connects while a save is being made waits for the next one: they do not have the inputs since its tick.
// If the copy fails, the thread saves in the game's normal way, with the pause.
#define _GNU_SOURCE
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef uint8_t u8; typedef uint64_t u64;
#define AT(p, off, type) (*(type *)((u8 *)(p) + (off)))
#define VIRTUAL(obj, off) (AT(AT(obj, 0, u8 *), off, void *))

static void say(const char *f, ...) {
  char s[600]; va_list a; va_start(a, f); vsnprintf(s, sizeof s, f, a); va_end(a);
  fprintf(stdout, "[background-join] %s\n", s); fflush(stdout);
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

// ---- the game ----
typedef struct { const char *name; u8 *p; size_t size; } Sym;
enum { SAVE, DO_SAVE, SAVE_AS, MUTEX, APPLY, UPDATE, SET_STATE, PROGRESS, VT_SAVER, SAVER_PROGRESS, SAVER_D0, VT_ACTION, ACTION_COPY,
       SCRIPT_EVENTS, ASYNC_SAVE, DYNAMIC_CAST, TI_REPLAY, TI_LISTENER, PATH_CLEAR, SCRIPT_COMMANDS, VT_HANDLER, VT_MANAGER, FINISHED, FINISHED2, FINISHED3, SYMS };
#define STR "NSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"
static Sym S[SYMS] = {
  [SAVE] = {"_ZN21ParallelScenarioSaver4saveESt8functionIFvvEEP8ScenarioRKN10Filesystem4PathERK" STR "b8SaveType"},
  [DO_SAVE] = {"_ZN21ParallelScenarioSaver6doSaveEPS_"},
  [SAVE_AS] = {"_ZN8Scenario6saveAsERKN10Filesystem4PathERK" STR "S3_P16ProgressObserver8SaveType"},
  [MUTEX] = {"_ZN8Scenario18savingLoadingMutexE"},
  [APPLY] = {"_ZN24ServerMultiplayerManager24applySynchronizerActionsEv"},
  [UPDATE] = {"_ZN24ServerMultiplayerManager14updateInternalEv"},
  [SET_STATE] = {"_ZN24ServerMultiplayerManager8setStateE26ServerMultiplayerStateType"},
  [PROGRESS] = {"_ZN24ServerMultiplayerManager16MapSavingHandler16onProgressUpdateEf"},
  [VT_SAVER] = {"_ZTV21ParallelScenarioSaver"}, [SAVER_PROGRESS] = {"_ZN21ParallelScenarioSaver16onProgressUpdateEf"}, [SAVER_D0] = {"_ZN21ParallelScenarioSaverD0Ev"},
  [VT_ACTION] = {"_ZTV25MapReadyForDownloadAction"}, [ACTION_COPY] = {"_ZN25MapReadyForDownloadActionC2ERKS_"},
  [SCRIPT_EVENTS] = {"_ZNK10LuaContext12scriptEventsB5cxx11Ev"},
  [ASYNC_SAVE] = {"_ZN18AsyncScenarioSaver4saveESt8functionIFvvEEP8ScenarioRKN10Filesystem4PathERK" STR "bP14InfoBoxManager8SaveTypeS2_S2_"},
  [DYNAMIC_CAST] = {"__dynamic_cast"}, [TI_REPLAY] = {"_ZTI11ReplaySaver"}, [TI_LISTENER] = {"_ZTI13InputListener"},
  [PATH_CLEAR] = {"_ZNSt10filesystem7__cxx114path5clearEv"},
  [SCRIPT_COMMANDS] = {"_ZNK10LuaContext14scriptCommandsB5cxx11Ev"},
  [VT_HANDLER] = {"_ZTVN24ServerMultiplayerManager16MapSavingHandlerE"}, [FINISHED] = {"_ZN24ServerMultiplayerManager16MapSavingHandler10onFinishedEv"}, [VT_MANAGER] = {"_ZTV24ServerMultiplayerManager"},
  [FINISHED2] = {"_ZN24ServerMultiplayerManager19onMapSavingFinishedEv"}, [FINISHED3] = {"_ZThn16_N24ServerMultiplayerManager19onMapSavingFinishedEv"},
};
#define FN(i, ret, ...) ((ret (*)(__VA_ARGS__))S[i].p)
// Offsets that were the same in every version so far; the patterns in install() contain the first ones, so a change is noticed.
enum { M_SCENARIO = 0x1a8, M_SAVER = 0x1c8, M_SYNC = 0x248, M_HANDLER = 0x2b8, SY_WAITING = 0x60, SC_SAVING = 0x738, SC_LISTENER = 0x750, SC_LUA = 0x760,
       SV_STATE = 0x68, SV_TYPE = 0x6c, SV_CANCEL = 0x74, SV_SCENARIO = 0x78 /* part of a linked list: leave it alone */, SV_DIR = 0x90, SV_PREVIEW = 0xb8, SV_NAME = 0xe0,
       A_SIZE = 0xc8, A_TICK = 0x20, A_EVENTS = 0x68, A_COMMANDS = 0x98, IN_GAME = 3, SAVING = 10, TYPE_JOIN = 1 };
static int map_tick, replay_stream;                                               // read from the game's code

// ---- one save ----
enum { IDLE, STARTING, RUNNING, FAILED, NORMAL };                                 // FAILED: the thread waits for the game to stop; NORMAL: it may save now
static struct {
  _Atomic int phase, quit; _Atomic float progress;
  int pid, from, passes; u8 *manager, *scenario, *saver; u64 tick; double started, ready;
} job;
int bj_active;                                                                    // read by the patches: a copy is at work
static int use_template; static _Alignas(16) u8 template[A_SIZE];                 // what to tell the player, as it was at the fork
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static __thread int counted_down;                                                 // this thread's save is not in the map's counter of saves any more
static int enabled = 1, test_delay, test_fail; static double timeout = 120;

static void set_phase(int p) { pthread_mutex_lock(&lock); job.phase = p; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock); }

static void empty_map(u8 *m) { memset(m, 0, 0x30); AT(m, 0x18, u8 *) = AT(m, 0x20, u8 *) = m + 8; }        // std::map: root +0x10, first +0x18, last +0x20, count +0x28
static void swap_maps(u8 *a, u8 *b) {
  u8 t[0x30]; memcpy(t, a, 0x30); memcpy(a, b, 0x30); memcpy(b, t, 0x30);
  for (int i = 0; i < 2; i++) { u8 *m = i ? b : a, *root = AT(m, 0x10, u8 *); if (root) AT(root, 8, u8 *) = m + 8; else empty_map(m); }
}
static void forget_template(void) { if (use_template) ((void (*)(void *))VIRTUAL(template, 0))(template); use_template = 0; }
static void make_template(void) {                                                 // as at the end of the save in updateInternal
  forget_template(); memset(template, 0, sizeof template); AT(template, 0, u8 *) = S[VT_ACTION].p + 16;
  u8 *lua = AT(job.scenario, SC_LUA, u8 *);
  empty_map(template + 0x38);
  FN(SCRIPT_EVENTS, void, void *, void *)(template + A_EVENTS, lua);
  FN(SCRIPT_COMMANDS, void, void *, void *)(template + A_COMMANDS, AT(lua, 0x28, void *));
  AT(template, A_TICK, u64) = job.tick; use_template = 1;
}

// The copy shares the memory of the game, but what the game changes meanwhile exists twice. At worst that is everything.
static int enough_memory(void) {
  long long free_kb = 0, game_kb = 0; char s[256]; FILE *f;
  if ((f = fopen("/proc/meminfo", "re"))) { while (fgets(s, sizeof s, f)) if (sscanf(s, "MemAvailable: %lld", &free_kb) == 1) break; fclose(f); }
  if ((f = fopen("/proc/self/status", "re"))) { while (fgets(s, sizeof s, f)) if (sscanf(s, "RssAnon: %lld", &game_kb) == 1) break; fclose(f); }
  if (!free_kb || free_kb > game_kb / 2 + 1000000) return 1;
  say("too little memory for a background save (%.1f GB free, the game uses %.1f GB): saving with a pause", free_kb / 1e6, game_kb / 1e6); return 0;
}

// The copy tells the game how far it is: a number from 0 to 1, and 2 at the end.
static struct { void **vt; int to; u8 rest[0x100]; } observer; static void *observer_vt[8];
static void tell(void *o, float x) { (void)o; if (write(observer.to, &x, sizeof x) != sizeof x) _exit(2); }

static __attribute__((noreturn)) void copy_main(pid_t parent, int to) {           // only this thread exists here
  prctl(PR_SET_PDEATHSIG, SIGKILL); if (getppid() != parent) _exit(1);
  for (const int *s = (int[]){SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE, SIGTERM, SIGINT, SIGHUP, 0}; *s; s++) signal(*s, SIG_DFL);     // not the game's crash report
  if (nice(5)) {}
  int f = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC); if (f >= 0) { if (write(f, "1000", 4)) {} close(f); }                // if the memory runs out: this process, not the game
  if (test_delay) sleep(test_delay);
  if (test_fail) abort();
  memcpy(observer_vt, S[VT_SAVER].p + 16, sizeof observer_vt); observer_vt[3] = tell; observer.vt = observer_vt; observer.to = to;
  u8 *s = job.saver;
  // (an exception of the game finds nobody who catches it: abort, and the game sees that the copy failed)
  FN(SAVE_AS, void, void *, void *, void *, void *, void *, int)(job.scenario, s + SV_DIR, s + SV_NAME, s + SV_PREVIEW, &observer, TYPE_JOIN);
  tell(0, 2); _exit(0);
}

// Instead of ParallelScenarioSaver::save() in applySynchronizerActions. Returns the new ParallelScenarioSaver.
static void *start_save(void *done, u8 *scenario, void *dir, void *name, int b, int type, u8 *manager) {
  typedef void *(*Save)(void *, u8 *, void *, void *, int, int); int p[2];
  forget_template();
  if (type != TYPE_JOIN || !enabled || !enough_memory() || pipe2(p, O_CLOEXEC)) return ((Save)S[SAVE].p)(done, scenario, dir, name, b, type);
  double t0 = now(); u8 *map = ((u8 *(*)(void *))VIRTUAL(manager, 0))(manager);
  job.manager = manager; job.scenario = scenario; job.tick = AT(map, map_tick, u64); job.quit = 0; job.progress = 0; job.started = t0;
  // Otherwise what waits to be written to the replay is written twice, by the game and by the copy.
  u8 *l = AT(scenario, SC_LISTENER, u8 *);
  if (l && (l = FN(DYNAMIC_CAST, void *, void *, void *, void *, long)(l, S[TI_LISTENER].p, S[TI_REPLAY].p, 0))) {
    u8 *stream = AT(AT(l, 0x10, u8 *), replay_stream, u8 *); ((void (*)(void *))VIRTUAL(stream, 0x18))(stream);
  }
  make_template();
  set_phase(STARTING);
  job.saver = ((Save)S[SAVE].p)(done, scenario, dir, name, b, type);              // makes the preview picture, and starts the thread: it waits in thread_save()
  pid_t me = getpid(), pid = fork();
  if (!pid) { close(p[0]); copy_main(me, p[1]); }
  close(p[1]); bj_active = 1; job.passes = 0;
  if (pid < 0) { say("fork: %s", strerror(errno)); close(p[0]); }
  else {
    job.pid = pid; job.from = p[0];
    atomic_fetch_sub(&AT(scenario, SC_SAVING, _Atomic long), 1);                  // nobody needs to keep off the map
    say("tick %llu: a player joins, saving in the background (the game stopped for %.0f ms)", (unsigned long long)job.tick, (now() - t0) * 1000);
  }
  if (pid < 0) atomic_fetch_sub(&AT(scenario, SC_SAVING, _Atomic long), 1);
  set_phase(pid < 0 ? FAILED : RUNNING);
  return job.saver;
}

// In the thread, instead of Scenario::saveAs() in ParallelScenarioSaver::doSave.
static void thread_save(u8 *scenario, void *dir, void *name, void *preview, u8 *saver, int type) {
  typedef void (*SaveAs)(u8 *, void *, void *, void *, void *, int);
  if (type != TYPE_JOIN || job.phase == IDLE) { ((SaveAs)S[SAVE_AS].p)(scenario, dir, name, preview, saver, type); return; }
  pthread_mutex_unlock((void *)S[MUTEX].p);                                       // doSave has it; other saves need not wait for us
  pthread_mutex_lock(&lock); while (job.phase == STARTING) pthread_cond_wait(&changed, &lock); int phase = job.phase; pthread_mutex_unlock(&lock);
  if (phase == RUNNING) {
    float x = 0; int ended = 0; double last = now(); const char *why = NULL;
    while (x < 2 && !why) {
      struct pollfd q = {job.from, POLLIN, 0}; int n = poll(&q, 1, 100);
      if (n > 0) { if (read(job.from, &x, sizeof x) == sizeof x) { last = now(); if (x <= 1) job.progress = x; } else { why = "it ended early"; ended = 1; } }
      else if (job.quit || (AT(saver, SV_CANCEL, u8) & 1)) why = "cancelled";
      else if (now() - last > timeout) why = "it does not get further";
    }
    if (why && !ended) kill(job.pid, SIGKILL);                                    // (after its end, the number could be that of another program)
    close(job.from); int st; while (waitpid(job.pid, &st, 0) < 0 && errno == EINTR) {}             // (the game may have done this)
    if (!why || job.quit) {
      if (!why) job.ready = now();
      pthread_mutex_lock((void *)S[MUTEX].p); counted_down = 1; return;
    }
    say("the background save failed (%s): saving again, with a pause", why);
    set_phase(FAILED);
  }
  pthread_mutex_lock(&lock); while (job.phase == FAILED && !job.quit) pthread_cond_wait(&changed, &lock); phase = job.phase; pthread_mutex_unlock(&lock);
  pthread_mutex_lock((void *)S[MUTEX].p);
  if (phase == FAILED) { counted_down = 1; return; }                              // the server ends
  // The copy may have removed the picture. Path: a std::string first.
  if (AT(preview, 8, u64) && access(AT(preview, 0, char *), R_OK)) FN(PATH_CLEAR, void, void *)(preview);
  ((SaveAs)S[SAVE_AS].p)(scenario, dir, name, preview, saver, type);
}

// At the end of doSave, instead of counting down.
static void count_down(u8 *saver) { if (!counted_down) atomic_fetch_sub(&AT(AT(saver, SV_SCENARIO, u8 *), SC_SAVING, _Atomic long), 1); }

// In applySynchronizerActions, after the loop over those who wait. This is where the game itself starts a save.
void bj_pass_end(void) {
  if (!bj_active) return;
  if (!job.passes++) { FN(SET_STATE, void, void *, int)(job.manager, IN_GAME); return; }      // the game goes on. (Until here all who waited could still be added to this save.)
  if (job.phase != FAILED) return;
  bj_active = 0; forget_template(); atomic_fetch_add(&AT(job.scenario, SC_SAVING, _Atomic long), 1);
  FN(SET_STATE, void, void *, int)(job.manager, SAVING); set_phase(NORMAL);       // from here on it is a normal save
}

// In updateInternal, instead of "is the state InGameSavingMap": 1 = look whether the save is ready.
int bj_poll(void) {
  if (*(_Atomic int *)(job.saver + SV_STATE)) {
    bj_active = 0; set_phase(IDLE); double t = now();
    say("tick %llu: saved in %.2f s, checksum %.2f s; the player gets the map of tick %llu", (unsigned long long)AT(((u8 *(*)(void *))VIRTUAL(job.manager, 0))(job.manager), map_tick, u64),
        job.ready - job.started, t - job.ready, (unsigned long long)job.tick);
    return 1;
  }
  if (job.phase == RUNNING) ((void (*)(void *, float))S[PROGRESS].p)(job.manager + M_HANDLER, job.progress);       // shown to the players
  return 0;
}

// In updateInternal, when the message "the map is ready" for a player has been put together.
void bj_fix_action(u8 *action) {
  if (!use_template) return;
  _Alignas(16) u8 t[A_SIZE]; FN(ACTION_COPY, void, void *, void *)(t, template);
  swap_maps(action + A_EVENTS, t + A_EVENTS); swap_maps(action + A_COMMANDS, t + A_COMMANDS);
  AT(action, A_TICK, u64) = job.tick; ((void (*)(void *))VIRTUAL(t, 0))(t);
}

// After any save, such as an autosave, the game forgets for whom it was saving. Not while ours is still being made.
// The function exists three times.
static void keep_waiting(int function, void *object) {
  u8 *sync = bj_active ? AT(job.manager, M_SYNC, u8 *) : NULL, *end = sync ? AT(sync, SY_WAITING + 8, u8 *) : NULL;
  FN(function, void, void *)(object);                                             // empties the std::vector: end = begin
  if (sync) AT(sync, SY_WAITING + 8, u8 *) = end;
}
static void finished1(void *o) { keep_waiting(FINISHED, o); }
static void finished2(void *o) { keep_waiting(FINISHED2, o); }
static void finished3(void *o) { keep_waiting(FINISHED3, o); }

// The destructor of ParallelScenarioSaver waits for the thread, so the thread must not wait for the game.
static void delete_saver(u8 *saver) {
  if (saver == job.saver) {
    pthread_mutex_lock(&lock); job.quit = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock);
    if (bj_active) { say("the server ends: background save cancelled"); bj_active = 0; forget_template(); }
  }
  FN(SAVER_D0, void, void *)(saver);
  if (saver == job.saver) { job.saver = NULL; job.phase = IDLE; }
}

// ---- patches ----
static u8 *stubs; static int used;
static int find(const Sym *f, int from, const char *pattern, int *v) {            // hex bytes, ".." any, "{}" a number of 4 bytes, "<>" one of 1. Position of the match, or -1
  for (int i = from; i < (int)f->size; i++) {
    int n = i, k = 0; const char *c = pattern;
    for (; *c; ) {
      if (*c == ' ') { c++; continue; }
      if (n + 4 > (int)f->size) break;
      if (*c == '{') { if (v) memcpy(&v[k++], f->p + n, 4); n += 4; }
      else if (*c == '<') { if (v) v[k++] = (int8_t)f->p[n]; n++; }
      else { if (*c != '.' && f->p[n] != strtoul((char[]){c[0], c[1], 0}, NULL, 16)) break; n++; }
      c += 2;
    }
    if (!*c) return i;
  }
  return -1;
}
static int once(const Sym *f, const char *pattern, int *v) { int i = find(f, 0, pattern, v); return i >= 0 && find(f, i + 1, pattern, NULL) < 0 ? i : -1; }
static u8 *target(u8 *insn, int len) { int32_t r; memcpy(&r, insn + len - 4, 4); return insn + len + r; }
static int call_to(const Sym *f, u8 *to) {                                        // the only call of it
  int found = -1; for (int i = 0; i + 5 <= (int)f->size; i++) if (f->p[i] == 0xe8 && target(f->p + i, 5) == to) { if (found >= 0) return -1; found = i; }
  return found;
}
static void put(const char *hex) { for (; *hex; hex += 2) { while (*hex == ' ') hex++; if (!*hex) break; stubs[used++] = strtoul((char[]){hex[0], hex[1], 0}, NULL, 16); } }
static void put_ptr(const void *p) { memcpy(stubs + used, &p, 8); used += 8; }
static void put_rel(const u8 *to) { int32_t r = to - (stubs + used + 4); memcpy(stubs + used, &r, 4); used += 4; }
static void write_code(u8 *at, const u8 *code, int n) {
  u8 *page = (u8 *)((uintptr_t)at & ~4095ul); size_t len = at + n - page;
  mprotect(page, len, PROT_READ | PROT_WRITE | PROT_EXEC); memcpy(at, code, n); mprotect(page, len, PROT_READ | PROT_EXEC);
}
static void redirect(u8 *at, u8 op, int len, const u8 *to) { u8 c[16]; memset(c, 0x90, sizeof c); c[0] = op; int32_t r = to - (at + 5); memcpy(c + 1, &r, 4); write_code(at, c, len); }

static u8 *near(u8 *code) {                                                       // within reach of a jump
  for (long d = 0x10000; d < 0x60000000; d += 0x100000) {
    u8 *a = (u8 *)(((uintptr_t)code - d) & ~4095ul), *p = mmap(a, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == a) return p;
    if (p != MAP_FAILED) munmap(p, 4096);
  }
  return NULL;
}

static void set_method(void **at, void *f) { void *page = (void *)((uintptr_t)at & ~4095ul); mprotect(page, 4096, PROT_READ | PROT_WRITE); *at = f; mprotect(page, 4096, PROT_READ); }

static const char *install(void) {
  int v[4], gate, gate_out, check, fix, count, n, c_save, c_as, c_tree; const Sym *a = &S[APPLY], *u = &S[UPDATE];
  // cmp %rcx,%rbx; je out; or %al,..: is somebody waiting for the map?
  if ((gate = once(a, "48 39 cb 0f 84 {} 08 45", v)) < 0) return "the loop over the waiting players";
  gate_out = gate + 9 + v[0];
  // out: mov ..,%rdi; call (the destructor of a set); add ..,%rsp
  if (gate_out < 0 || gate_out > (int)a->size || find(a, gate_out, "48 8b bd {} e8 {} 48 81 c4", NULL) != gate_out) return "the end of that loop";
  c_tree = gate_out + 7;
  if ((c_save = call_to(a, S[SAVE].p)) < 0) return "the start of the save";
  // the manager in this function: mov 0x1a8(%r13),%rax
  if (find(a, 0, "49 8b 85 a8 01 00 00", NULL) < 0 || find(a, 0, "c8 01 00 00", NULL) < 0) return "the manager";
  if ((n = find(a, 0, "ff 10 48 05 {}", v)) < 0 || n > gate || (map_tick = v[0]) <= 0 || map_tick > 0x1000) return "the tick";
  if ((c_as = call_to(&S[DO_SAVE], S[SAVE_AS].p)) < 0 ||
      find(&S[DO_SAVE], 0, "4c 8d b3 90 00 00 00 48 8d 93 e0 00 00 00 48 8d 8b b8 00 00 00 44 8b 4b 6c 4c 89 f6 49 89 d8 e8", NULL) != c_as - 31) return "the thread that saves";
  // mov 0x78(%rbx),%rax; lock decq 0x738(%rax); lea the mutex,%rdi; call unlock
  if ((count = once(&S[DO_SAVE], "48 8b 43 78 f0 48 ff 88 38 07 00 00 48 8d 3d {} e8", NULL)) < 0 || find(&S[DO_SAVE], count + 1, "38 07 00 00", NULL) != count + 8 || find(&S[SAVE], 0, "f0 48 ff 86 38 07 00 00", NULL) < 0) return "the counter of saves";
  // call *(%rax); and $-2,%eax; cmp $10,%eax; jne out; mov 0x1c8(manager),%rdi; call isFinished
  if ((check = once(u, "ff 10 83 e0 fe 83 f8 0a 0f 85 {} 49 8b", v)) < 0 || find(u, check, "c8 01 00 00 e8", NULL) > check + 20) return "the check whether the save is ready";
  // The message (in %r14) is ready: a call, then mov 0x248(manager),%rax and so on.
  if ((fix = once(u, "e8 {} 49 8b 84 24 48 02 00 00 4c 8b a8 a8 01 00 00", NULL)) < 0 || find(u, 0, "49 89 b6 90 00 00 00", NULL) < 0) return "the message to the player";
  if ((n = call_to(&S[ASYNC_SAVE], S[DYNAMIC_CAST].p)) < 0 || find(&S[ASYNC_SAVE], n, "48 8b 40 10 48 8b 78 <> 48 8b 07 ff 50 18", v) != n + 10 || find(&S[ASYNC_SAVE], n - 40, "48 8b b8 50 07 00 00", NULL) > n) return "the replay";
  replay_stream = v[0];
  void **vt = (void **)(S[VT_SAVER].p + 16);
  if (vt[1] != S[SAVER_D0].p || vt[3] != S[SAVER_PROGRESS].p) return "the methods of the saver";
  void **vh = (void **)(S[VT_HANDLER].p + 16), **vm = (void **)S[VT_MANAGER].p; int f2 = 0, f3 = 0;
  for (int i = 0; i < (int)(S[VT_MANAGER].size / 8); i++) { if (vm[i] == S[FINISHED2].p) f2 = i; if (vm[i] == S[FINISHED3].p) f3 = i; }
  if (vh[2] != S[FINISHED].p || vh[3] != S[PROGRESS].p || !f2 || !f3) return "the end of other saves";
  for (int i = FINISHED; i <= FINISHED3; i++) if (find(&S[i], 0, "4d 8b b7 48 02 00 00", NULL) < 0 || find(&S[i], 0, "49 8b 46 60 49 39 46 68 74 04 49 89 46 68", NULL) < 0) return "the end of other saves";
  if (!(stubs = near(S[APPLY].p))) return "memory near the game";

  // start_save(.., manager), the 7th parameter is on the stack: push manager; movabs $start_save,%rax; call *%rax; add $8,%rsp; ret
  u8 *s_save = stubs + used;
  if (find(a, c_save, "48 8b 4d <> 48 8b b9 c8 01 00 00", v) != c_save + 5) return "the manager at the start of the save";      // it is a variable: mov -x(%rbp),%rcx
  put("ff 75"); stubs[used++] = v[0];
  put("48 b8"); put_ptr(start_save); put("ff d0 48 83 c4 08 c3");
  used = (used + 15) & ~15;
  u8 *s_as = stubs + used; put("48 b8"); put_ptr(thread_save); put("ff e0"); used = (used + 15) & ~15;
  // mov %rbx,%rdi; count_down(saver)
  u8 *s_count = stubs + used; put("48 83 ec 08 48 89 df 48 b8"); put_ptr(count_down); put("ff d0 48 83 c4 08 c3"); used = (used + 15) & ~15;
  // gate: movabs $bj_active,%r11; cmpl $0,(%r11); jne out; cmp %rcx,%rbx; je out; jmp on   (%r11 is free there: a call came shortly before)
  u8 *s_gate = stubs + used; put("49 bb"); put_ptr(&bj_active); put("41 83 3b 00 0f 85"); put_rel(a->p + gate_out); put("48 39 cb 0f 84"); put_rel(a->p + gate_out); put("e9"); put_rel(a->p + gate + 9); used = (used + 15) & ~15;
  // the end: call the destructor of the set, then bj_pass_end
  u8 *s_end = stubs + used; put("48 83 ec 08 e8"); put_rel(target(a->p + c_tree, 5)); put("48 b8"); put_ptr(bj_pass_end); put("ff d0 48 83 c4 08 c3"); used = (used + 15) & ~15;
  // the check: cmp $10,%eax; je yes; bj_active? no -> out; bj_poll() ? yes : out
  int out; memcpy(&out, u->p + check + 10, 4); u8 *yes = u->p + check + 14, *no = yes + out;
  u8 *s_check = stubs + used; put("83 f8 0a 0f 84"); put_rel(yes); put("48 b8"); put_ptr(&bj_active); put("83 38 00 0f 84"); put_rel(no); put("48 b8"); put_ptr(bj_poll); put("ff d0 85 c0 0f 85"); put_rel(yes); put("e9"); put_rel(no); used = (used + 15) & ~15;
  // the message: the call that was there, then bj_fix_action(message)
  u8 *s_fix = stubs + used; put("48 83 ec 08 e8"); put_rel(target(u->p + fix, 5)); put("4c 89 f7"); put("48 b8"); put_ptr(bj_fix_action); put("ff d0 48 83 c4 08 c3");
  mprotect(stubs, 4096, PROT_READ | PROT_EXEC);

  redirect(a->p + c_save, 0xe8, 5, s_save); redirect(S[DO_SAVE].p + c_as, 0xe8, 5, s_as); redirect(S[DO_SAVE].p + count, 0xe8, 12, s_count);
  redirect(a->p + gate, 0xe9, 9, s_gate); redirect(a->p + c_tree, 0xe8, 5, s_end);
  redirect(u->p + check + 5, 0xe9, 9, s_check); redirect(u->p + fix, 0xe8, 5, s_fix);
  set_method(&vt[1], delete_saver); set_method(&vh[2], finished1); set_method(&vm[f2], finished2); set_method(&vm[f3], finished3);
  return NULL;
}

__attribute__((constructor)) static void init(void) {
  char exe[4096]; ssize_t l = readlink("/proc/self/exe", exe, sizeof exe - 1); if (l <= 0) return;
  exe[l] = 0; if (strcmp(strrchr(exe, '/') + 1, "factorio")) return;             // (programs started by the game get this library too)
  const char *e = getenv("BACKGROUND_JOIN"); if (e && !strcmp(e, "0")) { enabled = 0; return; }
  if ((e = getenv("BACKGROUND_JOIN_TIMEOUT")) && atof(e) > 0) timeout = atof(e);
  if ((e = getenv("BACKGROUND_JOIN_TEST_DELAY"))) test_delay = atoi(e);
  if ((e = getenv("BACKGROUND_JOIN_TEST_FAIL"))) test_fail = atoi(e);
  int f = open(exe, O_RDONLY | O_CLOEXEC); struct stat st; if (f < 0 || fstat(f, &st)) return;
  const u8 *file = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, f, 0); close(f); if (file == MAP_FAILED) return;
  const Elf64_Ehdr *eh = (void *)file; const Elf64_Shdr *sh = (void *)(file + eh->e_shoff);
  const Elf64_Phdr *ph = (void *)getauxval(AT_PHDR); u8 *base = (u8 *)ph - eh->e_phoff;
  if (eh->e_type == ET_EXEC) base = NULL;
  for (int i = 0; i < eh->e_shnum; i++) if (sh[i].sh_type == SHT_SYMTAB) {
    const Elf64_Sym *y = (void *)(file + sh[i].sh_offset); const char *str = (char *)file + sh[sh[i].sh_link].sh_offset;
    for (size_t k = 0; k < sh[i].sh_size / sizeof *y; k++) {
      const char *n = str + y[k].st_name; if (n[0] != '_' || !y[k].st_value) continue;
      for (int j = 0; j < SYMS; j++)
        if (!S[j].p && !strcmp(n, S[j].name)) S[j].p = base + y[k].st_value, S[j].size = y[k].st_size;
    }
  }
  munmap((void *)file, st.st_size);
  const char *bad = NULL;
  for (int j = 0; j < SYMS && !bad; j++) if (!S[j].p) bad = S[j].name;
  if (!bad) bad = install();
  if (bad) { enabled = 0; say("does not work with this version of Factorio, so nothing is changed (not found: %s)", bad); }
  else say("ready: players can join without a pause");
}
