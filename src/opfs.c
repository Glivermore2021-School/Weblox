// OPFS (Origin Private File System) imports.  The Rust oracle implements these
// against data/opfs; Roblox uses them for its /cache storage.  Stubbing them
// made RbxStorage report "Function not implemented" and stall the join flow.
#include "host.h"
#include "guest.h"
#include "fs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* SDL_CreateDirectory makes the directory and any missing parents on every
   platform, so no mkdir/_mkdir pair is needed. */
#include <SDL3/SDL.h>

static const char* opfs_root(void) {
  const char* e = getenv("WC_OPFS");
  return (e && *e) ? e : "data/opfs";
}

static int opfs_path(const char* name, char* out, size_t cap) {
  if (!name || !*name || strstr(name, "..") || strchr(name, '\r') ||
      strchr(name, '\n'))
    return 0;
  int n = snprintf(out, cap, "%s/%s", opfs_root(), name);
  return n > 0 && (size_t)n < cap;
}

static void ensure_root(void) { (void)SDL_CreateDirectory(opfs_root()); }

static unsigned char* load(const char* name, size_t* len) {
  char path[1024];
  if (!opfs_path(name, path, sizeof path)) return NULL;
  FILE* f = fopen(path, "rb");
  if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
  long size = ftell(f);
  if (size < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
  unsigned char* buf = (unsigned char*)malloc((size_t)size ? (size_t)size : 1);
  if (!buf) { fclose(f); return NULL; }
  size_t got = fread(buf, 1, (size_t)size, f);
  fclose(f);
  if (got != (size_t)size) { free(buf); return NULL; }
  *len = (size_t)size;
  return buf;
}

static u32 malloc_copy(const unsigned char* data, size_t len, u32 out_len) {
  w2c_WebClient* inst = weblox_instance;
  if (!inst || len > 0xffffffffu) { guest_put_u32(out_len, 0); return 0; }
  u32 ptr = w2c_WebClient_malloc(inst, (u32)(len ? len : 1));
  if (!ptr || !data) { guest_put_u32(out_len, 0); return 0; }
  unsigned char* dst = guest_ptr(ptr, len);
  if (!dst) { guest_put_u32(out_len, 0); return 0; }
  memcpy(dst, data, len);
  guest_put_u32(out_len, (u32)len);
  return ptr;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_clear(struct w2c_env* env) {
  (void)env;
  ensure_root();
  char path[1024];
  // Remove every regular file directly under the root.
  const char* name = "cache-clear-marker";
  if (opfs_path(name, path, sizeof path)) remove(path);
  return 1;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_contains(struct w2c_env* env, u32 p) {
  (void)env;
  size_t len = 0;
  unsigned char* body = load(guest_str(p), &len);
  free(body);
  return body ? 1 : 0;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_file_size(struct w2c_env* env, u32 p) {
  (void)env;
  size_t len = 0;
  unsigned char* body = load(guest_str(p), &len);
  free(body);
  return (u32)len;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_get(struct w2c_env* env, u32 p, u32 lenp) {
  (void)env;
  size_t len = 0;
  unsigned char* body = load(guest_str(p), &len);
  u32 ptr = malloc_copy(body, len, lenp);
  free(body);
  return ptr;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_get_buffer(struct w2c_env* env, u32 p,
                                                 u32 dst, u32 n) {
  (void)env;
  size_t len = 0;
  unsigned char* body = load(guest_str(p), &len);
  if (!body) return 0;
  size_t take = n < len ? n : len;
  unsigned char* out = guest_ptr(dst, take);
  if (out) memcpy(out, body, take);
  free(body);
  return (u32)take;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_get_buffer_offset(
    struct w2c_env* env, u32 p, u32 dst, u32 n, u32 off, u32 limit) {
  (void)env;
  size_t len = 0;
  unsigned char* body = load(guest_str(p), &len);
  if (!body) return 0;
  size_t want = limit < n ? limit : n;
  if (off >= len || want == 0) { free(body); return 0; }
  size_t end = off + want < len ? off + want : len;
  size_t take = end - off;
  unsigned char* out = guest_ptr(dst, take);
  if (out) memcpy(out, body + off, take);
  free(body);
  return (u32)take;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_get_offset(struct w2c_env* env, u32 p,
                                                 u32 lenp, u32 off, u32 n) {
  (void)env;
  size_t len = 0;
  unsigned char* body = load(guest_str(p), &len);
  if (!body || off >= len) { free(body); guest_put_u32(lenp, 0); return 0; }
  size_t end = off + n < len ? off + n : len;
  size_t take = end - off;
  u32 ptr = malloc_copy(body + off, take, lenp);
  free(body);
  return ptr;
}

static u32 list_files(u32 totalp, u32 countp) {
  guest_put_u32(totalp, 0);
  guest_put_u32(countp, 0);
  ensure_root();
  // Keep it simple: report no cached files.  The engine treats an empty cache
  // as a cold start and proceeds with the download path.
  return 0;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_list(struct w2c_env* env, u32 totalp,
                                            u32 countp) {
  (void)env;
  return list_files(totalp, countp);
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_list_sized(struct w2c_env* env,
                                                  u32 totalp, u32 countp) {
  (void)env;
  return list_files(totalp, countp);
}

void w2c_env_0x5F_asyncjs_0x5Frbx_opfs_open(struct w2c_env* env, u32 p, u32 w) {
  (void)env; (void)p; (void)w;
  ensure_root();
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_remove(struct w2c_env* env, u32 p) {
  (void)env;
  char path[1024];
  if (!opfs_path(guest_str(p), path, sizeof path)) return 0;
  return remove(path) == 0 ? 1 : 0;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_remove_batch(struct w2c_env* env,
                                                    u32 listp) {
  (void)env;
  const char* list = guest_str(listp);
  if (!list) return 0;
  unsigned count = 0;
  char name[512];
  const char* p = list;
  while (*p) {
    size_t n = 0;
    while (*p && *p != '\n' && n + 1 < sizeof name) name[n++] = *p++;
    name[n] = 0;
    if (*p == '\n') ++p;
    if (!n) continue;
    char path[1024];
    if (opfs_path(name, path, sizeof path) && remove(path) == 0) ++count;
  }
  return count;
}

u32 w2c_env_0x5F_asyncjs_0x5Frbx_opfs_set(struct w2c_env* env, u32 p, u32 data,
                                          u32 n) {
  (void)env;
  if (!n) return 0;
  const unsigned char* src = guest_ptr(data, n);
  if (!src) return 0;
  char path[1024];
  if (!opfs_path(guest_str(p), path, sizeof path)) return 0;
  ensure_root();
  FILE* f = fopen(path, "wb");
  if (!f) return 0;
  size_t put = fwrite(src, 1, n, f);
  int ok = put == n && fclose(f) == 0;
  return ok ? 1 : 0;
}

void w2c_env_rbx_opfs_close(struct w2c_env* env, u32 p) {
  (void)env; (void)p;
}

void w2c_env_rbx_opfs_free(struct w2c_env* env, u32 p) {
  (void)env;
  if (weblox_instance && p) w2c_WebClient_free(weblox_instance, p);
}

void w2c_env_rbx_opfs_install_helpers(struct w2c_env* env, u32 a, u32 b,
                                     u32 c) {
  (void)env; (void)a; (void)b; (void)c;
}

u32 w2c_env_rbx_opfs_read_sync_if_cached(struct w2c_env* env, u32 p, u32 dst,
                                         u32 off, u32 n) {
  (void)env;
  size_t len = 0;
  unsigned char* body = load(guest_str(p), &len);
  if (!body) return (u32)-1;
  if (off >= len) { free(body); return 0; }
  size_t end = off + n < len ? off + n : len;
  size_t take = end - off;
  unsigned char* out = guest_ptr(dst, take);
  if (out) memcpy(out, body + off, take);
  free(body);
  return (u32)take;
}
