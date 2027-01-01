// jail: runs the engine on one untrusted job. Order matters: limits, filesystem rules, drop to the
// job's own user, then a syscall filter, then exec. Any failure to apply a layer is fatal (exit 126),
// except Landlock on a kernel that lacks it (the job user's file permissions still apply); --probe
// says which layers this machine has, and --need-landlock makes that absence fatal too.
//
//   jail --probe
//   jail --uid N --cpu SECONDS --mem BYTES --fsize BYTES --threads N --rw DIR [--ro PATH]... [--need-landlock] -- PROGRAM ARGS...
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

// Landlock, declared here so the build does not depend on the host's kernel headers.
struct ll_ruleset_attr { uint64_t handled_access_fs; };
struct __attribute__((packed)) ll_path_beneath { uint64_t allowed_access; int32_t parent_fd; };
#define LL_EXECUTE (1ULL << 0)
#define LL_WRITE_FILE (1ULL << 1)
#define LL_READ_FILE (1ULL << 2)
#define LL_READ_DIR (1ULL << 3)
#define LL_ALL_V1 ((1ULL << 13) - 1)
#ifndef __NR_landlock_create_ruleset
#define __NR_landlock_create_ruleset 444
#define __NR_landlock_add_rule 445
#define __NR_landlock_restrict_self 446
#endif

static void die(const char* what)
{
   fprintf(stderr, "jail: %s: %s\n", what, strerror(errno));
   exit(126);
}

static int landlock_abi(void)
{
   long v = syscall(__NR_landlock_create_ruleset, NULL, 0, 1U);
   return v < 0 ? 0 : (int)v;
}

static void ll_allow(int ruleset, const char* path, uint64_t access)
{
   int fd = open(path, O_PATH | O_CLOEXEC);
   if (fd < 0)
      return; // a path this image does not have grants nothing
   struct stat st;
   if (fstat(fd, &st) == 0 && !S_ISDIR(st.st_mode))
      access &= LL_EXECUTE | LL_WRITE_FILE | LL_READ_FILE;
   struct ll_path_beneath rule = { access, fd };
   if (syscall(__NR_landlock_add_rule, ruleset, 1, &rule, 0) != 0)
      die("landlock rule");
   close(fd);
}

static void limit(int which, unsigned long long value)
{
   struct rlimit r = { value, value };
   if (setrlimit(which, &r) != 0)
      die("setrlimit");
}

// ---- seccomp ------------------------------------------------------------------------------------
#if defined(__x86_64__)
#define ARCH_NOW AUDIT_ARCH_X86_64
#elif defined(__aarch64__)
#define ARCH_NOW AUDIT_ARCH_AARCH64
#else
#error "jail supports x86_64 and aarch64"
#endif

#define DENY(nr) \
   BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)

static void seccomp_install(void)
{
   struct sock_filter f[] = {
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ARCH_NOW, 1, 0),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
#if defined(__x86_64__)
      // x32 calls carry the same arch value with bit 30 set: refuse them all.
      BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000u, 0, 1),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
      // network
      DENY(__NR_socket), DENY(__NR_socketpair), DENY(__NR_connect), DENY(__NR_bind), DENY(__NR_listen),
      DENY(__NR_accept), DENY(__NR_accept4), DENY(__NR_sendto), DENY(__NR_sendmsg),
      DENY(__NR_sendmmsg), DENY(__NR_io_uring_setup),
      // other processes
      DENY(__NR_ptrace), DENY(__NR_process_vm_readv), DENY(__NR_process_vm_writev), DENY(__NR_kill),
      DENY(__NR_pidfd_open), DENY(__NR_pidfd_getfd), DENY(__NR_pidfd_send_signal), DENY(__NR_setsid),
      DENY(__NR_setpgid),
      // links would let a job make the server read a file that is not its own
      DENY(__NR_symlinkat), DENY(__NR_linkat),
#ifdef __NR_symlink
      DENY(__NR_symlink), DENY(__NR_link),
#endif
      // the machine itself
      DENY(__NR_mount), DENY(__NR_umount2), DENY(__NR_pivot_root), DENY(__NR_chroot), DENY(__NR_unshare),
      DENY(__NR_setns), DENY(__NR_keyctl), DENY(__NR_add_key), DENY(__NR_request_key), DENY(__NR_bpf),
      DENY(__NR_perf_event_open), DENY(__NR_userfaultfd), DENY(__NR_execveat),
      // no child processes: threads only
#ifdef __NR_fork
      DENY(__NR_fork), DENY(__NR_vfork),
#endif
      // clone3 cannot be inspected by a filter; ENOSYS makes the C library use clone.
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone3, 0, 1),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone, 0, 4),
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
      BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, CLONE_THREAD, 1, 0),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
   };
   struct sock_fprog prog = { (unsigned short)(sizeof f / sizeof f[0]), f };
   if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) != 0)
      die("seccomp");
}

int main(int argc, char** argv)
{
   if (argc == 2 && strcmp(argv[1], "--probe") == 0)
   {
      if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0)
         die("no_new_privs");
      seccomp_install();
      printf("{\"seccomp\":true,\"landlock\":%d}\n", landlock_abi());
      return 0;
   }

   unsigned long long uid = 0, cpu = 0, mem = 0, fsize = 0, threads = 0;
   const char* rw = NULL;
   const char* ro[64];
   int nro = 0, needLandlock = 0, i = 1;
   for (; i < argc && strcmp(argv[i], "--") != 0; i++)
   {
      const char* a = argv[i];
      if (!strcmp(a, "--need-landlock")) { needLandlock = 1; continue; }
      if (i + 1 >= argc) { errno = EINVAL; die(a); }
      const char* v = argv[++i];
      if (!strcmp(a, "--uid")) uid = strtoull(v, NULL, 10);
      else if (!strcmp(a, "--cpu")) cpu = strtoull(v, NULL, 10);
      else if (!strcmp(a, "--mem")) mem = strtoull(v, NULL, 10);
      else if (!strcmp(a, "--fsize")) fsize = strtoull(v, NULL, 10);
      else if (!strcmp(a, "--threads")) threads = strtoull(v, NULL, 10);
      else if (!strcmp(a, "--rw")) rw = v;
      else if (!strcmp(a, "--ro") && nro < 64) ro[nro++] = v;
      else { errno = EINVAL; die(a); }
   }
   if (i >= argc - 1 || uid < 1000 || !cpu || !mem || !fsize || !threads || !rw)
   {
      errno = EINVAL;
      die("usage");
   }
   char** run = &argv[i + 1];

   limit(RLIMIT_CPU, cpu);
   limit(RLIMIT_DATA, mem);
   limit(RLIMIT_FSIZE, fsize);
   limit(RLIMIT_NPROC, threads); // counted per user, and each job has its own
   limit(RLIMIT_NOFILE, 256);
   limit(RLIMIT_CORE, 0);
   limit(RLIMIT_MEMLOCK, 0);
   limit(RLIMIT_MSGQUEUE, 0);
   // A write past RLIMIT_FSIZE should end the job, not be ignored.
   signal(SIGXFSZ, SIG_DFL);

   if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0)
      die("no_new_privs");

   int abi = landlock_abi();
   if (abi > 0)
   {
      struct ll_ruleset_attr attr = { LL_ALL_V1 };
      int ruleset = (int)syscall(__NR_landlock_create_ruleset, &attr, sizeof attr, 0);
      if (ruleset < 0)
         die("landlock ruleset");
      for (int r = 0; r < nro; r++)
         ll_allow(ruleset, ro[r], LL_READ_FILE | LL_READ_DIR);
      // The only things that may be run: the program itself and the loader and libraries it maps.
      ll_allow(ruleset, run[0], LL_EXECUTE | LL_READ_FILE);
      ll_allow(ruleset, "/usr/lib", LL_EXECUTE | LL_READ_FILE | LL_READ_DIR);
      ll_allow(ruleset, "/lib64", LL_EXECUTE | LL_READ_FILE | LL_READ_DIR);
      ll_allow(ruleset, rw, LL_ALL_V1 & ~LL_EXECUTE);
      ll_allow(ruleset, "/dev/null", LL_READ_FILE | LL_WRITE_FILE);
      if (syscall(__NR_landlock_restrict_self, ruleset, 0) != 0)
         die("landlock restrict");
      close(ruleset);
   }
   else if (needLandlock)
   {
      errno = ENOSYS;
      die("landlock");
   }

   if (setgroups(0, NULL) != 0 || setresgid((gid_t)uid, (gid_t)uid, (gid_t)uid) != 0 ||
       setresuid((uid_t)uid, (uid_t)uid, (uid_t)uid) != 0)
      die("drop user");
   // A user change clears this; keep the job unreadable and undumpable by others.
   prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
   if (chdir(rw) != 0)
      die("chdir");
   umask(077);
   seccomp_install();
   execv(run[0], run);
   die("exec");
}
