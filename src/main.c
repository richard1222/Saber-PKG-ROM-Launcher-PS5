/* PS5 convert extras — three ps5link web-UI tiles from one source.
   APP=1 Health Checker (PS3 Health+HDD+Thermal merged) port 8735
   APP=2 PKG/ROM Launcher frontend                      port 8736
   APP=3 Artemis usercheat viewer for nexHEN            port 8737
   Single-threaded iterative HTTP, no fork/pthread, open()+getdents()
   (opendir broken in titles), heap/static buffers (tiny FW14.42 stack),
   hand-declared ps5link catalog imports only. Read-only apps: nothing
   is written, launched, installed or deleted from inside the tile.
   If the title sandbox blocks /mnt or /data the UI says so honestly. */
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

extern void *malloc(size_t);
extern void *realloc(void *, size_t);
extern void free(void *);
extern void *memcpy(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern int memcmp(const void *, const void *, size_t);
extern size_t strlen(const char *);
extern int strcmp(const char *, const char *);
extern int strncmp(const char *, const char *, size_t);
extern char *strchr(const char *, int);
extern char *strrchr(const char *, int);
extern char *strstr(const char *, const char *);
extern int snprintf(char *, size_t, const char *, ...);
extern int vsnprintf(char *, size_t, const char *, va_list);
extern int sscanf(const char *, const char *, ...);
extern int atoi(const char *);
extern int open(const char *, int, ...);
extern int close(int);
extern long read(int, void *, size_t);
extern long lseek(int, long, int);
extern int getdents(int, char *, int);
extern int socket(int, int, int);
extern int bind(int, const void *, unsigned int);
extern int listen(int, int);
extern int accept(int, void *, unsigned int *);
extern long send(int, const void *, size_t, int);
extern long recv(int, void *, size_t, int);
extern int shutdown(int, int);
extern int setsockopt(int, int, int, const void *, unsigned int);
extern int sceKernelSendNotificationRequest(int, void *, size_t, int);
#if APP == 1
extern int sceKernelGetCpuTemperature(int *);
extern int sceKernelGetSocSensorTemperature(int, int *);
extern int sysctlbyname(const char *, void *, size_t *, void *, size_t);
extern long time(long *);
extern int clock_gettime(int, void *);
extern size_t sceKernelGetDirectMemorySize(void);
extern size_t sceKernelAvailableDirectMemorySize(void);
extern size_t sceKernelAvailableFlexibleMemorySize(void);
extern size_t sceKernelConfiguredFlexibleMemorySize(void);
#endif

#ifndef APP
#define APP 1
#endif
#if APP == 1
#define PORT 8735
#define APPNAME "PS5 Health Checker"
#elif APP == 2
#define PORT 8736
#define APPNAME "PKG ROM Launcher"
#else
#define PORT 8737
#define APPNAME "Artemis Cheat Viewer"
#endif

#define O_RDONLY 0
#define O_DIRECTORY 0x00020000
#define SEEK_END 2
#define DT_DIR 4
#define MAX_ENT 4096

static void notify(const char *fmt, ...) {
  static char req[3120];
  va_list ap;
  memset(req, 0, sizeof req);
  va_start(ap, fmt);
  vsnprintf(req + 45, 3075, fmt, ap);
  va_end(ap);
  sceKernelSendNotificationRequest(0, req, sizeof req, 0);
}

typedef struct { char *buf; size_t len, cap; } sb_t;
static void sb_put(sb_t *s, const char *data, size_t n) {
  if (s->len + n + 1 > s->cap) {
    size_t cap = s->cap ? s->cap : 8192;
    while (s->len + n + 1 > cap) cap *= 2;
    s->buf = realloc(s->buf, cap);
    if (!s->buf) { s->len = s->cap = 0; return; }
    s->cap = cap;
  }
  memcpy(s->buf + s->len, data, n);
  s->len += n;
  s->buf[s->len] = 0;
}
static void sb_str(sb_t *s, const char *z) { sb_put(s, z, strlen(z)); }
static void sb_fmt(sb_t *s, const char *fmt, ...) {
  char tmp[1024];
  va_list ap; va_start(ap, fmt);
  vsnprintf(tmp, sizeof tmp, fmt, ap);
  va_end(ap);
  sb_str(s, tmp);
}
static void sb_html(sb_t *s, const char *z) {
  for (; *z; z++) {
    if (*z == '&') sb_str(s, "&amp;");
    else if (*z == '<') sb_str(s, "&lt;");
    else if (*z == '>') sb_str(s, "&gt;");
    else if (*z == '"') sb_str(s, "&quot;");
    else sb_put(s, z, 1);
  }
}
static void fmt_size(char *buf, size_t cap, long long n) {
  if (n < 0) snprintf(buf, cap, "?");
  else if (n < 1024) snprintf(buf, cap, "%lld B", n);
  else if (n < 1024LL * 1024) snprintf(buf, cap, "%.1f KB", n / 1024.0);
  else if (n < 1024LL * 1024 * 1024) snprintf(buf, cap, "%.1f MB", n / 1048576.0);
  else snprintf(buf, cap, "%.2f GB", n / 1073741824.0);
}

static long long file_size(const char *path) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) return -1;
  long long sz = (long long)lseek(fd, 0, SEEK_END);
  close(fd);
  return sz;
}
static int read_head(const char *path, char *buf, int want) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) return -1;
  int got = 0;
  while (got < want) {
    long r = read(fd, buf + got, (size_t)(want - got));
    if (r <= 0) break;
    got += (int)r;
  }
  close(fd);
  return got;
}
static int has_ext(const char *name, const char *ext) {
  size_t nl = strlen(name), el = strlen(ext);
  if (nl <= el) return 0;
  const char *p = name + nl - el;
  for (size_t i = 0; i < el; i++) {
    char a = p[i], b = ext[i];
    if (a >= 'A' && a <= 'Z') a += 32;
    if (a != b) return 0;
  }
  return 1;
}

/* ---- generic entry list ---- */
typedef struct {
  char path[512];
  char name[160];
  char kind[24];
  char extra[160];
  long long size;
} ent_t;
static ent_t *ents;
static int nents, scan_capped;
static long long scan_bytes;
static int roots_ok, roots_tried, walk_errors;
static long long walk_budget; /* entries left to visit */

static void add_ent(const char *path, const char *name, const char *kind,
                    long long size) {
  if (nents >= MAX_ENT) { scan_capped = 1; return; }
  ent_t *e = &ents[nents++];
  memset(e, 0, sizeof *e);
  snprintf(e->path, sizeof e->path, "%s", path);
  snprintf(e->name, sizeof e->name, "%s", name);
  snprintf(e->kind, sizeof e->kind, "%s", kind);
  e->size = size;
  if (size > 0) scan_bytes += size;
}

#if APP == 2
static const char *rom_exts[] = {
  ".z64", ".n64", ".v64", ".nes", ".smc", ".sfc", ".gb", ".gbc", ".gba",
  ".nds", ".iso", ".bin", ".cue", ".chd", ".pbp", ".cso", ".wbfs", ".rvz",
  ".xci", ".nsp", ".3ds", ".cia", ".gcm", ".gcz", ".adf", ".d64", ".tap",
  ".tzx", ".rom", ".gg", ".sms", ".md", ".gen", ".32x", ".pce", ".ws",
  ".wsc", ".ngp", ".ngc", ".vec", ".a26", ".a78", ".lnx", ".jag", ".min",
  ".pak", ".wad", ".grp", ".rts", NULL
};
static const char *classify(const char *name) {
  if (has_ext(name, ".pkg")) return "PKG";
  for (int i = 0; rom_exts[i]; i++)
    if (has_ext(name, rom_exts[i])) return "ROM";
  return NULL;
}
#elif APP == 3
static const char *classify(const char *name) {
  if (has_ext(name, ".json")) return "nexHEN json";
  if (has_ext(name, ".shn")) return "SHN";
  if (has_ext(name, ".mc4")) return "MC4";
  if (has_ext(name, ".ncl")) return "Artemis ncl";
  return NULL;
}
#endif

/* Iterative walk with explicit stack (tiny main-thread stack). */
typedef struct { char path[512]; int depth; } frame_t;
static frame_t *stack;
#define MAX_DEPTH 5
#if APP == 1
/* health: per-root totals + largest tile folders */
typedef struct {
  char root[128];
  int readable, tiles, files, capped;
  long long bytes;
} root_stat_t;
static root_stat_t rstats[8];
static int nrstats;
static void walk_root_health(const char *root) {
  root_stat_t *rs = &rstats[nrstats++];
  memset(rs, 0, sizeof *rs);
  snprintf(rs->root, sizeof rs->root, "%s", root);
  roots_tried++;
  int fd = open(root, O_RDONLY | O_DIRECTORY);
  if (fd < 0) return;
  close(fd);
  rs->readable = 1;
  roots_ok++;
  int sp = 0;
  snprintf(stack[sp].path, 512, "%s", root);
  stack[sp].depth = 0;
  sp++;
  char *buf = malloc(32768);
  if (!buf) return;
  while (sp > 0) {
    sp--;
    char dir[512];
    int depth = stack[sp].depth;
    snprintf(dir, sizeof dir, "%s", stack[sp].path);
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    if (dfd < 0) { walk_errors++; continue; }
    int n;
    while ((n = getdents(dfd, buf, 32768)) > 0) {
      int off = 0;
      while (off + 8 <= n) {
        unsigned char *e = (unsigned char *)buf + off;
        unsigned int reclen = e[4] | (e[5] << 8);
        unsigned int type = e[6];
        unsigned int namlen = e[7];
        if (reclen < 8 || off + (int)reclen > n) break;
        char name[256];
        if (namlen > 255) namlen = 255;
        memcpy(name, e + 8, namlen);
        name[namlen] = 0;
        off += (int)reclen;
        if (name[0] == '.' || !name[0]) continue;
        if (--walk_budget < 0) { rs->capped = 1; scan_capped = 1; continue; }
        char child[640];
        if (snprintf(child, sizeof child, "%s/%s", dir, name) >= (int)sizeof child)
          continue;
        int isdir = (type == DT_DIR);
        if (type == 0) {
          int pfd = open(child, O_RDONLY | O_DIRECTORY);
          if (pfd >= 0) { close(pfd); isdir = 1; }
        }
        if (isdir) {
          if (depth == 0 && strlen(name) == 9 &&
              name[0] >= 'A' && name[0] <= 'Z')
            rs->tiles++;
          if (depth < MAX_DEPTH && sp < 2048) {
            snprintf(stack[sp].path, 512, "%s", child);
            stack[sp].depth = depth + 1;
            sp++;
          }
        } else {
          long long sz = file_size(child);
          rs->files++;
          if (sz > 0) rs->bytes += sz;
          else if (sz < 0) walk_errors++;
        }
      }
    }
    close(dfd);
  }
  free(buf);
}
#else
static void walk_root(const char *root) {
  roots_tried++;
  int fd = open(root, O_RDONLY | O_DIRECTORY);
  if (fd < 0) return;
  close(fd);
  roots_ok++;
  int sp = 0;
  snprintf(stack[sp].path, 512, "%s", root);
  stack[sp].depth = 0;
  sp++;
  char *buf = malloc(32768);
  if (!buf) return;
  while (sp > 0) {
    sp--;
    char dir[512];
    int depth = stack[sp].depth;
    snprintf(dir, sizeof dir, "%s", stack[sp].path);
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    if (dfd < 0) { walk_errors++; continue; }
    int n;
    while ((n = getdents(dfd, buf, 32768)) > 0) {
      int off = 0;
      while (off + 8 <= n) {
        unsigned char *e = (unsigned char *)buf + off;
        unsigned int reclen = e[4] | (e[5] << 8);
        unsigned int type = e[6];
        unsigned int namlen = e[7];
        if (reclen < 8 || off + (int)reclen > n) break;
        char name[256];
        if (namlen > 255) namlen = 255;
        memcpy(name, e + 8, namlen);
        name[namlen] = 0;
        off += (int)reclen;
        if (name[0] == '.' || !name[0]) continue;
        if (--walk_budget < 0) { scan_capped = 1; continue; }
        char child[640];
        if (snprintf(child, sizeof child, "%s/%s", dir, name) >= (int)sizeof child)
          continue;
        int isdir = (type == DT_DIR);
        if (type == 0) {
          int pfd = open(child, O_RDONLY | O_DIRECTORY);
          if (pfd >= 0) { close(pfd); isdir = 1; }
        }
        if (isdir) {
          if (depth < MAX_DEPTH && sp < 2048) {
            snprintf(stack[sp].path, 512, "%s", child);
            stack[sp].depth = depth + 1;
            sp++;
          }
        } else {
          const char *kind = classify(name);
          if (kind) add_ent(child, name, kind, file_size(child));
        }
      }
    }
    close(dfd);
  }
  free(buf);
}
#endif

static void rescan(void) {
  if (!ents) ents = malloc(sizeof(ent_t) * MAX_ENT);
  if (!stack) stack = malloc(sizeof(frame_t) * 2048);
  nents = 0;
  scan_capped = 0;
  scan_bytes = 0;
  roots_ok = roots_tried = walk_errors = 0;
  walk_budget = 300000;
  if (!ents || !stack) return;
#if APP == 1
  nrstats = 0;
  walk_root_health("/mnt/ext0");
  walk_root_health("/mnt/ext1");
  walk_root_health("/data/homebrew");
  walk_root_health("/mnt/usb0");
#elif APP == 2
  walk_root("/mnt/ext0");
  walk_root("/mnt/ext1");
  walk_root("/mnt/usb0");
  walk_root("/data/homebrew");
  walk_root("/data/roms");
#else
  walk_root("/data/nexHEN/cheats");
  walk_root("/data/GoldHEN/cheats");
  walk_root("/data/GoldHEN");
  walk_root("/data/etaHEN/cheats");
  walk_root("/data/etaHEN");
  walk_root("/user/data/nexHEN/cheats");
#endif
  /* sort by name (simple insertion, n is bounded) */
  for (int i = 1; i < nents; i++) {
    ent_t tmp = ents[i];
    int j = i - 1;
    while (j >= 0 && strcmp(ents[j].name, tmp.name) > 0) {
      ents[j + 1] = ents[j];
      j--;
    }
    ents[j + 1] = tmp;
  }
}

/* ---- HTTP ---- */
static int send_all(int fd, const void *buf, size_t n) {
  const char *p = (const char *)buf;
  while (n) {
    long w = send(fd, p, n, 0);
    if (w <= 0) return -1;
    p += w; n -= (size_t)w;
  }
  return 0;
}
static void send_body(int fd, const char *ctype, const char *body, size_t len) {
  char hdr[512];
  int n = snprintf(hdr, sizeof hdr,
    "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lld\r\n"
    "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
    ctype, (long long)len);
  send_all(fd, hdr, (size_t)n);
  if (len) send_all(fd, body, len);
}
static void page_head(sb_t *s, const char *accent) {
  sb_fmt(s,
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>%s</title><style>"
    "body{font-family:system-ui,sans-serif;background:#101820;color:#e8f4f8;margin:16px}"
    "a{color:%s}table{border-collapse:collapse;width:100%%}"
    "td,th{border:1px solid #2a3a44;padding:6px;text-align:left;font-size:14px}"
    ".bad{color:#ffb347}.ok{color:#7be495}.mut{color:#8aa0ab}"
    "button{background:%s;border:0;padding:10px 16px;border-radius:6px;font-size:16px}"
    "input{padding:10px;font-size:16px;width:90%%;max-width:480px}"
    "pre{white-space:pre-wrap;word-break:break-all;background:#0a0f14;padding:10px}"
    ".card{border:1px solid #2a3a44;border-radius:8px;padding:12px;margin:10px 0}"
    "</style></head><body><h1>%s</h1>", APPNAME, accent, accent, APPNAME);
}

#if APP == 1
static void temp_row(sb_t *s, const char *label, int rc, int raw) {
  if (rc != 0) {
    sb_fmt(s, "<tr><td>%s</td><td class=bad>unavailable (rc %d)</td></tr>",
           label, rc);
  } else if (raw > 1000) {
    sb_fmt(s, "<tr><td>%s</td><td class=ok>%.1f &deg;C "
              "<span class=mut>(raw %d, millidegree scale)</span></td></tr>",
           label, raw / 1000.0, raw);
  } else {
    sb_fmt(s, "<tr><td>%s</td><td class=ok>%d &deg;C "
              "<span class=mut>(raw %d)</span></td></tr>", label, raw, raw);
  }
}
static void sysctl_str(sb_t *s, const char *label, const char *name) {
  char buf[256];
  size_t len = sizeof buf - 1;
  memset(buf, 0, sizeof buf);
  int rc = sysctlbyname(name, buf, &len, NULL, 0);
  if (rc == 0 && buf[0]) {
    sb_fmt(s, "<tr><td>%s</td><td>", label);
    sb_html(s, buf);
    sb_str(s, "</td></tr>");
  } else {
    sb_fmt(s, "<tr><td>%s</td><td class=mut>unavailable</td></tr>", label);
  }
}
static void sysctl_int(sb_t *s, const char *label, const char *name) {
  long long v = 0;
  size_t len = sizeof v;
  int rc = sysctlbyname(name, &v, &len, NULL, 0);
  if (rc == 0)
    sb_fmt(s, "<tr><td>%s</td><td>%lld</td></tr>", label, v);
  else
    sb_fmt(s, "<tr><td>%s</td><td class=mut>unavailable</td></tr>", label);
}
static char readtest_result[512] = "Not run yet this session.";
static void run_readtest(void) {
  /* Sequential read of up to 32 MB from the first readable big file
     found under /mnt/ext0 (depth 2), timed. Read-only. */
  struct { long sec; long nsec; } t0, t1;
  char *buf = malloc(1048576);
  if (!buf) {
    snprintf(readtest_result, sizeof readtest_result, "Out of memory.");
    return;
  }
  const char *roots[3] = {"/mnt/ext0", "/mnt/ext1", "/mnt/usb0"};
  char target[640] = {0};
  long long target_size = 0;
  for (int r = 0; r < 3 && !target[0]; r++) {
    int fd = open(roots[r], O_RDONLY | O_DIRECTORY);
    if (fd < 0) continue;
    char *db = malloc(32768);
    if (!db) { close(fd); break; }
    int n;
    while (!target[0] && (n = getdents(fd, db, 32768)) > 0) {
      int off = 0;
      while (off + 8 <= n && !target[0]) {
        unsigned char *e = (unsigned char *)db + off;
        unsigned int reclen = e[4] | (e[5] << 8);
        unsigned int type = e[6];
        unsigned int namlen = e[7];
        if (reclen < 8 || off + (int)reclen > n) break;
        char name[256];
        if (namlen > 255) namlen = 255;
        memcpy(name, e + 8, namlen);
        name[namlen] = 0;
        off += (int)reclen;
        if (name[0] == '.' || !name[0] || (type != 0 && type != DT_DIR))
          continue;
        char eboot[640];
        snprintf(eboot, sizeof eboot, "%s/%s/eboot.bin", roots[r], name);
        long long sz = file_size(eboot);
        if (sz > 1048576) {
          snprintf(target, sizeof target, "%s", eboot);
          target_size = sz;
        }
      }
    }
    free(db);
    close(fd);
  }
  if (!target[0]) {
    snprintf(readtest_result, sizeof readtest_result,
             "No readable tile eboot.bin over 1 MB found under "
             "/mnt/ext0, /mnt/ext1 or /mnt/usb0 (sandbox may block them).");
    free(buf);
    return;
  }
  int fd = open(target, O_RDONLY);
  if (fd < 0) {
    snprintf(readtest_result, sizeof readtest_result,
             "Could not open %s for the read test.", target);
    free(buf);
    return;
  }
  clock_gettime(4 /* CLOCK_MONOTONIC-ish */, &t0);
  long long want = target_size < 32LL * 1048576 ? target_size : 32LL * 1048576;
  long long done = 0;
  int errors = 0;
  while (done < want) {
    long r = read(fd, buf, 1048576);
    if (r < 0) { errors++; break; }
    if (r == 0) break;
    done += r;
  }
  clock_gettime(4, &t1);
  close(fd);
  free(buf);
  double secs = (t1.sec - t0.sec) + (t1.nsec - t0.nsec) / 1e9;
  char szb[64];
  fmt_size(szb, sizeof szb, done);
  if (secs > 0.001)
    snprintf(readtest_result, sizeof readtest_result,
             "Read %s from %s in %.2f s = %.1f MB/s, %d read error(s).",
             szb, target, secs, done / 1048576.0 / secs, errors);
  else
    snprintf(readtest_result, sizeof readtest_result,
             "Read %s from %s (too fast to time), %d read error(s).",
             szb, target, errors);
}
static void render_page(int fd) {
  sb_t s = {0};
  page_head(&s, "#37d5e8");
  sb_str(&s, "<p>Merged PS3 Health + HDD Check + Thermal Bench, rebuilt "
             "for PS5. Read-only: nothing is written or changed.</p>"
             "<div class=card><h2>Thermal</h2><table>");
  int raw = 0;
  temp_row(&s, "CPU", sceKernelGetCpuTemperature(&raw), raw);
  for (int i = 0; i < 4; i++) {
    char label[64];
    snprintf(label, sizeof label, "SoC sensor %d", i);
    raw = 0;
    temp_row(&s, label, sceKernelGetSocSensorTemperature(i, &raw), raw);
  }
  sb_str(&s, "</table><p class=mut>Refresh the page to re-read. Raw "
             "values shown so a wrong scale is obvious, not hidden.</p></div>"
             "<div class=card><h2>System</h2><table>");
  sysctl_str(&s, "OS", "kern.ostype");
  sysctl_str(&s, "OS release", "kern.osrelease");
  sysctl_str(&s, "Model", "hw.model");
  sysctl_str(&s, "Machine", "hw.machine");
  sysctl_int(&s, "CPU cores (hw.ncpu)", "hw.ncpu");
  {
    long long boot[2] = {0, 0};
    size_t len = sizeof boot;
    long now = time(NULL);
    if (sysctlbyname("kern.boottime", boot, &len, NULL, 0) == 0 && boot[0] > 0 &&
        now > boot[0]) {
      long up = now - (long)boot[0];
      sb_fmt(&s, "<tr><td>Uptime</td><td>%ld h %ld m %ld s</td></tr>",
             up / 3600, (up % 3600) / 60, up % 60);
    } else {
      sb_str(&s, "<tr><td>Uptime</td><td class=mut>unavailable</td></tr>");
    }
  }
  {
    char a[64], b[64], c[64], d[64];
    fmt_size(a, sizeof a, (long long)sceKernelGetDirectMemorySize());
    fmt_size(b, sizeof b, (long long)sceKernelAvailableDirectMemorySize());
    fmt_size(c, sizeof c, (long long)sceKernelConfiguredFlexibleMemorySize());
    fmt_size(d, sizeof d, (long long)sceKernelAvailableFlexibleMemorySize());
    sb_fmt(&s,
      "<tr><td>Direct memory</td><td>%s total, %s available</td></tr>"
      "<tr><td>Flexible memory</td><td>%s configured, %s available</td></tr>",
      a, b, c, d);
  }
  sb_str(&s, "</table></div><div class=card><h2>Storage / HDD check</h2>");
  sb_fmt(&s, "<p>Roots readable: %d/%d. Walk errors: %d.%s</p>"
             "<table><tr><th>Root</th><th>Readable</th><th>Tiles</th>"
             "<th>Files</th><th>Scanned size</th></tr>",
         roots_ok, roots_tried, walk_errors,
         scan_capped ? " <span class=bad>Scan capped — totals are a floor, "
                       "not exact.</span>" : "");
  for (int i = 0; i < nrstats; i++) {
    char szb[64];
    fmt_size(szb, sizeof szb, rstats[i].bytes);
    sb_fmt(&s, "<tr><td>%s</td><td class=%s>%s</td><td>%d</td><td>%d</td>"
               "<td>%s%s</td></tr>",
           rstats[i].root, rstats[i].readable ? "ok" : "bad",
           rstats[i].readable ? "yes" : "no", rstats[i].tiles,
           rstats[i].files, szb, rstats[i].capped ? " (capped)" : "");
  }
  sb_str(&s, "</table><p>Read test: ");
  sb_html(&s, readtest_result);
  sb_str(&s, "</p><p><a href=/readtest><button>Run read test</button></a> "
             "<a href=/rescan><button>Rescan storage</button></a></p>"
             "<p class=mut>Free space is not shown: this title has no "
             "statfs import, so scanned size is reported instead of a "
             "made-up free figure. Check free space in PS5 Settings &gt; "
             "Storage.</p></div></body></html>");
  send_body(fd, "text/html; charset=utf-8", s.buf ? s.buf : "", s.len);
  free(s.buf);
}
#else
static void render_page(int fd) {
  sb_t s = {0};
#if APP == 2
  page_head(&s, "#e8b437");
  int npkg = 0, nrom = 0;
  for (int i = 0; i < nents; i++)
    if (!strcmp(ents[i].kind, "PKG")) npkg++; else nrom++;
  char szb[64];
  fmt_size(szb, sizeof szb, scan_bytes);
  sb_fmt(&s,
    "<p>Frontend catalog of installable PKG files and ROM/data files "
    "found on this PS5. Roots readable: %d/%d "
    "(/mnt/ext0, /mnt/ext1, /mnt/usb0, /data/homebrew, /data/roms). "
    "Found: <b>%d PKG</b>, <b>%d ROM/data</b>, %s total.%s</p>"
    "<p class=bad>Honest limit: a tile cannot launch games or install "
    "PKGs — ShadowMount cannot launch either. Use this list to find the "
    "exact path, then install the PKG from your usual installer or open "
    "the ROM in its emulator. Nothing here downloads ROMs; only files "
    "already on your drives are listed.</p>",
    roots_ok, roots_tried, npkg, nrom, szb,
    scan_capped ? " <span class=bad>List capped — rescan after tidying, "
                  "totals are a floor.</span>" : "");
  if (nents == 0)
    sb_str(&s, "<p class=bad>Nothing found. Either no PKG/ROM files are "
               "in those roots, or the title sandbox blocks them on this "
               "firmware. That empty result is the honest scan.</p>");
#else
  page_head(&s, "#b437e8");
  int njson = 0, nbin = 0;
  for (int i = 0; i < nents; i++)
    if (!strcmp(ents[i].kind, "nexHEN json")) njson++; else nbin++;
  char szb[64];
  fmt_size(szb, sizeof szb, scan_bytes);
  sb_fmt(&s,
    "<p>Artemis usercheat database/format viewer for nexHEN. Roots "
    "readable: %d/%d (/data/nexHEN/cheats, GoldHEN/etaHEN cheat folders, "
    "/user/data/nexHEN/cheats). Found: <b>%d nexHEN json</b>, "
    "<b>%d SHN/MC4/ncl</b>, %s total.%s Tap a file to inspect it.</p>",
    roots_ok, roots_tried, njson, nbin, szb,
    scan_capped ? " <span class=bad>List capped — totals are a floor.</span>"
                : "");
  if (nents == 0)
    sb_str(&s, "<p class=bad>No cheat files visible. Either the cheat "
               "folders are empty or the title sandbox blocks /data on "
               "this firmware. That empty result is the honest scan.</p>");
  sb_str(&s,
    "<div class=card><h2>Format guide</h2>"
    "<p><b>nexHEN/GoldHEN json</b> (what the in-game Cheats menu reads): "
    "top level <code>id</code> (title ID), <code>version</code>, "
    "<code>credits</code>, and <code>mods[]</code>. Each mod has "
    "<code>name</code>, <code>type</code> (checkbox/button), optional "
    "<code>description</code>, and <code>memory[]</code> entries with "
    "<code>offset</code> (hex, no 0x) plus <code>on</code>/<code>off</code> "
    "hex byte strings written/restored in the game process.</p>"
    "<p><b>Artemis PS3 usercheat (.ncl)</b>: plain-text code lines grouped "
    "under a game title/version header, each line a write type + address + "
    "value for the PS3 process. The mapping to nexHEN is: one Artemis "
    "cheat group becomes one <code>mods[]</code> entry, each code line "
    "becomes one <code>memory[]</code> entry (address &rarr; "
    "<code>offset</code>, value bytes &rarr; <code>on</code>, original "
    "bytes &rarr; <code>off</code>). Addresses do <b>not</b> carry over "
    "between PS3 and PS4/PS5 builds — a converted file is only valid for "
    "the exact title ID + version it was made for. This viewer never "
    "edits or applies cheats; applying stays in-game: PS button &rarr; "
    "Options &rarr; nexHEN Cheats, one at a time, never download/update "
    "from that menu.</p></div>");
#endif
  sb_str(&s,
    "<p><input id=q placeholder='Search name or path...' "
    "oninput=\"var v=this.value.toLowerCase();"
    "document.querySelectorAll('#t tr[data-s]').forEach(function(r){"
    "r.style.display=r.dataset.s.indexOf(v)>=0?'':'none'})\"> "
    "<a href=/rescan><button>Rescan</button></a></p>"
    "<table id=t><tr><th>Name</th><th>Type</th><th>Size</th><th>Path</th></tr>");
  for (int i = 0; i < nents; i++) {
    char esz[64];
    fmt_size(esz, sizeof esz, ents[i].size);
    sb_str(&s, "<tr data-s=\"");
    /* lowercase-ish search key: name + path as-is; JS lowercases query,
       names are mostly ASCII ids so also emit raw */
    sb_html(&s, ents[i].name);
    sb_str(&s, " ");
    sb_html(&s, ents[i].path);
    sb_str(&s, "\"><td>");
#if APP == 3
    sb_fmt(&s, "<a href=/view?i=%d>", i);
    sb_html(&s, ents[i].name);
    sb_str(&s, "</a>");
#else
    sb_html(&s, ents[i].name);
#endif
    sb_fmt(&s, "</td><td>%s</td><td>%s</td><td><small>", ents[i].kind, esz);
    sb_html(&s, ents[i].path);
    sb_str(&s, "</small></td></tr>");
  }
  sb_str(&s, "</table><script>document.querySelectorAll('#t tr[data-s]')"
             ".forEach(function(r){r.dataset.s=r.dataset.s.toLowerCase()})"
             "</script></body></html>");
  send_body(fd, "text/html; charset=utf-8", s.buf ? s.buf : "", s.len);
  free(s.buf);
}
#endif

#if APP == 3
static void render_view(int fd, int idx) {
  sb_t s = {0};
  page_head(&s, "#b437e8");
  if (idx < 0 || idx >= nents) {
    sb_str(&s, "<p class=bad>No such file. <a href=/>Back</a></p>"
               "</body></html>");
    send_body(fd, "text/html; charset=utf-8", s.buf ? s.buf : "", s.len);
    free(s.buf);
    return;
  }
  ent_t *e = &ents[idx];
  char szb[64];
  fmt_size(szb, sizeof szb, e->size);
  sb_str(&s, "<p><a href=/>&larr; All cheat files</a></p><h2>");
  sb_html(&s, e->name);
  sb_fmt(&s, "</h2><p>%s &middot; %s<br><small>", e->kind, szb);
  sb_html(&s, e->path);
  sb_str(&s, "</small></p>");
  char *buf = malloc(65537);
  if (!buf) {
    sb_str(&s, "<p class=bad>Out of memory.</p></body></html>");
    send_body(fd, "text/html; charset=utf-8", s.buf ? s.buf : "", s.len);
    free(s.buf);
    return;
  }
  int n = read_head(e->path, buf, 65536);
  if (n < 0) {
    sb_str(&s, "<p class=bad>Could not read this file (sandbox?).</p>");
  } else {
    buf[n] = 0;
    if (!strcmp(e->kind, "nexHEN json")) {
      /* extract id + mod names */
      const char *p = strstr(buf, "\"id\"");
      if (p) {
        const char *q1 = strchr(p + 4, '"');
        if (q1) {
          const char *q2 = strchr(q1 + 1, '"');
          if (q2 && q2 - q1 < 32) {
            char idb[32];
            memcpy(idb, q1 + 1, (size_t)(q2 - q1 - 1));
            idb[q2 - q1 - 1] = 0;
            sb_fmt(&s, "<p>Title ID in file: <b>%s</b></p>", idb);
          }
        }
      }
      sb_str(&s, "<h3>Mods in this file</h3><ul>");
      int mods = 0;
      const char *m = strstr(buf, "\"mods\"");
      const char *cur = m ? m : buf;
      while ((cur = strstr(cur, "\"name\"")) != NULL && mods < 200) {
        const char *q1 = strchr(cur + 6, '"');
        if (!q1) break;
        const char *q2 = strchr(q1 + 1, '"');
        if (!q2) break;
        char nameb[160];
        size_t len = (size_t)(q2 - q1 - 1);
        if (len >= sizeof nameb) len = sizeof nameb - 1;
        memcpy(nameb, q1 + 1, len);
        nameb[len] = 0;
        sb_str(&s, "<li>");
        sb_html(&s, nameb);
        sb_str(&s, "</li>");
        mods++;
        cur = q2 + 1;
      }
      if (mods == 0)
        sb_str(&s, "<li class=bad>No mod names found in the first 64 KB "
                   "— file may be malformed or use another layout.</li>");
      sb_fmt(&s, "</ul><p class=mut>%d mod(s) listed. Exact title ID + "
                 "version match required in-game; one cheat at a time.</p>",
             mods);
    } else {
      sb_str(&s, "<p class=mut>Binary cheat format (SHN/MC4) or Artemis "
                 "text. First bytes shown as text below; non-printable "
                 "bytes are shown as dots.</p>");
    }
    sb_str(&s, "<h3>File head (first 64 KB)</h3><pre>");
    int show = n < 16384 ? n : 16384;
    for (int i = 0; i < show; i++) {
      char c = buf[i];
      if (c == '<') sb_str(&s, "&lt;");
      else if (c == '>') sb_str(&s, "&gt;");
      else if (c == '&') sb_str(&s, "&amp;");
      else if (c == '\n' || c == '\t' || (c >= 32 && c < 127))
        sb_put(&s, &c, 1);
      else sb_str(&s, ".");
    }
    sb_str(&s, "</pre>");
    if (e->size > show)
      sb_fmt(&s, "<p class=mut>Truncated: file is %s.</p>", szb);
  }
  free(buf);
  sb_str(&s, "</body></html>");
  send_body(fd, "text/html; charset=utf-8", s.buf ? s.buf : "", s.len);
  free(s.buf);
}
#endif

static const char *find_ci(const char *hay, const char *needle) {
  size_t nl = strlen(needle);
  for (; *hay; hay++) {
    size_t i = 0;
    while (i < nl && hay[i]) {
      char a = hay[i], b = needle[i];
      if (a >= 'A' && a <= 'Z') a += 32;
      if (b >= 'A' && b <= 'Z') b += 32;
      if (a != b) break;
      i++;
    }
    if (i == nl) return hay;
  }
  return NULL;
}
static void handle_conn(int fd) {
  char *req = malloc(8192);
  if (!req) { close(fd); return; }
  size_t used = 0;
  while (used < 8191) {
    long r = recv(fd, req + used, 8191 - used, 0);
    if (r <= 0) break;
    used += (size_t)r;
    req[used] = 0;
    if (find_ci(req, "\r\n\r\n")) break;
  }
  req[used] = 0;
  char method[16] = {0}, target[1024] = {0};
  if (sscanf(req, "%15s %1023s", method, target) == 2 &&
      strcmp(method, "GET") == 0) {
    if (!strcmp(target, "/") || !strcmp(target, "/index.html")) {
      render_page(fd);
    } else if (!strcmp(target, "/rescan")) {
      rescan();
      render_page(fd);
#if APP == 1
    } else if (!strcmp(target, "/readtest")) {
      run_readtest();
      render_page(fd);
#endif
#if APP == 3
    } else if (!strncmp(target, "/view?i=", 8)) {
      render_view(fd, atoi(target + 8));
#endif
    } else {
      const char *b = "not found\n";
      send_body(fd, "text/plain", b, strlen(b));
    }
  } else {
    const char *b = "not found\n";
    send_body(fd, "text/plain", b, strlen(b));
  }
  free(req);
  shutdown(fd, 2);
  close(fd);
}

int main(void) {
  int s = socket(2 /* AF_INET */, 1 /* SOCK_STREAM */, 0);
  if (s < 0) { notify("%s: socket failed", APPNAME); return 1; }
  int one = 1;
  setsockopt(s, 0xffff /* SOL_SOCKET */, 0x0004 /* SO_REUSEADDR */, &one,
             sizeof one);
  struct {
    unsigned char len, family;
    unsigned short port;
    unsigned int addr;
    char zero[8];
  } addr;
  memset(&addr, 0, sizeof addr);
  addr.len = 16;
  addr.family = 2;
  addr.port = (unsigned short)((PORT << 8) | (PORT >> 8));
  if (bind(s, &addr, 16) != 0) {
    notify("%s: port %d busy (already running?)", APPNAME, PORT);
    close(s);
    return 1;
  }
  if (listen(s, 16) != 0) {
    notify("%s: listen failed", APPNAME);
    close(s);
    return 1;
  }
  rescan();
#if APP == 1
  notify("%s: http://192.168.1.103:%d", APPNAME, PORT);
#else
  notify("%s: http://192.168.1.103:%d (%d files)", APPNAME, PORT, nents);
#endif
  for (;;) {
    int fd = accept(s, NULL, NULL);
    if (fd < 0) continue;
    handle_conn(fd);
  }
  return 0;
}
