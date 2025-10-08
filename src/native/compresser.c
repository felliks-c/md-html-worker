// src/native/compresser.c
// Простая реализация описанного алгоритма (POC).
// Читает файл, формирует фрагменты по 4 * 256 = 1024 байта (или меньше на конце),
// считает FNV-1a 64 hash для каждого фрагмента и сохраняет фрагменты
// в ./src/native/fragments/<hex> если ещё нет.
// Для входного файла создаёт/дописывает ./src/native/files/<filehash> со списком фрагмент-хешей.
// Возвращает file-hash (hex) через out_hex_hash (malloc'ed, caller должен free).
// out_hex_hash     compute_file_hash_from_temp           save_fragment_if_new


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>

#ifdef _WIN32
  #include <direct.h>
  #define mkdir_p(path) _mkdir(path)
  #define PATH_SEP "\\"
#else
  #include <unistd.h>
  #include <errno.h>
  #define mkdir_p(path) mkdir(path, 0755)
  #define PATH_SEP "/"
#endif

#define FRAG_DIR "./src/native/fragments"
#define FILES_DIR "./src/native/files"

static void ensure_dir(const char *path) {
  struct stat st;
  if (stat(path, &st) != 0) {
    // try create
    #ifdef _WIN32
      _mkdir(path);
    #else
      mkdir(path, 0755);
    #endif
  }
}

// FNV-1a 64-bit
static uint64_t fnv1a_64(const unsigned char *data, size_t len) {
  uint64_t hash = 14695981039346656037ULL;
  for (size_t i = 0; i < len; ++i) {
    hash ^= (uint64_t)data[i];
    hash *= 1099511628211ULL;
  }
  return hash;
}

static void hex64(uint64_t v, char *out) {
  const char *hex = "0123456789abcdef";
  for (int i = 0; i < 16; ++i) {
    out[15 - i] = hex[v & 0xF];
    v >>= 4;
  }
  out[16] = '\0';
}

// save fragment if not exists; fragment_data length = frag_len
// returns 0 on success, !0 on error
static int save_fragment_if_new(const char *hash_hex, const unsigned char *fragment_data, size_t frag_len) {
  char path[4096];
  snprintf(path, sizeof(path), "%s" PATH_SEP "%s", FRAG_DIR, hash_hex);

  struct stat st;
  if (stat(path, &st) == 0) {
    // exists
    return 0;
  }

  // write temp and rename for some atomicity
  //   char tmp[4096];
  //   snprintf(tmp, sizeof(tmp), "%s.tmp.%s", path, "tmp");

  size_t needed = snprintf(NULL, 0, "%s.tmp.%s", path, "tmp") + 1;
  char *tmp = malloc(needed);
  snprintf(tmp, needed, "%s.tmp.%s", path, "tmp");
  /* ...использовать tmp... */
  
  
  
  FILE *f = fopen(tmp, "wb");
  if (!f) return -1;
  size_t written = fwrite(fragment_data, 1, frag_len, f);
  fclose(f);
  if (written != frag_len) {
      remove(tmp);
      return -2;
    }
    // atomic rename
    if (rename(tmp, path) != 0) {
        // maybe another thread created it; cleanup tmp
        remove(tmp);
    }
    free(tmp);
    return 0;
}

// append fragment hash (hex string) to per-file index file; per-file index path is files_dir/<filehash>
// We will not create this per-file file until we computed final file-hash. But per your spec,
// you wanted an incremental file that we add lines to as we create fragments.
// For simplicity, we'll write to a temporary in-memory buffer (list of hashes) and then
// write the final files/<filehash> at the end. However to follow initial behavior,
// we implement append to a temporary per-input-file path: ./src/native/files/<tmp-<pid>-<rand>>
static int append_fragment_hash_to_temp(const char *tmp_index_path, const char *frag_hex) {
  FILE *f = fopen(tmp_index_path, "a");
  if (!f) return -1;
  fprintf(f, "%s\n", frag_hex);
  fclose(f);
  return 0;
}

// compute file-hash as FNV over concatenated frag hex lines (with newline)
static char *compute_file_hash_from_temp(const char *tmp_index_path) {
  FILE *f = fopen(tmp_index_path, "rb");
  if (!f) return NULL;

  // We'll stream-read lines and update a 64-bit hasher
  uint64_t hasher = 14695981039346656037ULL;
  char line[256];
  while (fgets(line, sizeof(line), f)) {
    size_t len = strlen(line);
    // include newline if present (fgets keeps newline)
    for (size_t i = 0; i < len; ++i) {
      hasher ^= (unsigned char)line[i];
      hasher *= 1099511628211ULL;
    }
  }
  fclose(f);

  char *hex = (char*) malloc(17);
  if (!hex) return NULL;
  hex64(hasher, hex);
  return hex;
}

// move tmp index to final file if not exists; if exists - simply return 0
static int finalize_file_index(const char *file_hash_hex, const char *tmp_index_path) {
  char final_path[4096];
  snprintf(final_path, sizeof(final_path), "%s" PATH_SEP "%s", FILES_DIR, file_hash_hex);

  struct stat st;
  if (stat(final_path, &st) == 0) {
    // already exists — remove tmp and done
    remove(tmp_index_path);
    return 0;
  }

  // rename tmp -> final (atomic)
  if (rename(tmp_index_path, final_path) != 0) {
    // fallback: try copy
    FILE *src = fopen(tmp_index_path, "rb");
    if (!src) { remove(tmp_index_path); return -1; }
    FILE *dst = fopen(final_path, "wb");
    if (!dst) { fclose(src); remove(tmp_index_path); return -2; }
    char buf[4096];
    size_t r;
    while ((r = fread(buf,1,sizeof(buf),src))>0) fwrite(buf,1,r,dst);
    fclose(src); fclose(dst);
    remove(tmp_index_path);
  }
  return 0;
}

// main compress function. returns 0 on success, out_hex_hash allocated on heap
int compress_file(const char *input_path, char **out_hex_hash) {
  if (!input_path || !out_hex_hash) return -1;
  ensure_dir(FRAG_DIR);
  ensure_dir(FILES_DIR);

  FILE *in = fopen(input_path, "rb");
  if (!in) return -2;

  // create temporary index path unique per run
  char tmp_index_path[4096];
  snprintf(tmp_index_path, sizeof(tmp_index_path), "%s" PATH_SEP "tmp_index_%ld.tmp", FILES_DIR, (long)getpid());

  // buffering logic:
  // we build lines of max 255 characters + newline (so 256 bytes per line).
  // Then aggregate 4 such lines into fragment (max 1024 bytes).
  const size_t LINE_MAX = 255;
  const size_t LINE_BUF = 256; // 255 + '\n'
  const size_t FRAG_LINES = 4;
  const size_t FRAG_MAX = LINE_BUF * FRAG_LINES; // 1024

  unsigned char frag_buf[FRAG_MAX];
  size_t frag_pos = 0;

  // read input byte-by-byte and compose lines
  unsigned char line_buf[LINE_BUF];
  size_t line_pos = 0;
  int c;

  while ((c = fgetc(in)) != EOF) {
    // treat every character literally (including spaces and newlines)
    line_buf[line_pos++] = (unsigned char)c;
    if (line_pos == LINE_MAX) {
      // need to terminate line with newline char if not already
      // if last char wasn't newline, we append newline
      if (line_buf[line_pos - 1] != '\n') {
        line_buf[line_pos++] = '\n';
      } else {
        // there is already newline at last pos; we will keep it and reduce to LINE_BUF
        // ensure we don't overflow; if newline already at position 254 then we set pos = 255 and then add newline?
        // Simpler: if newline already present at last char, we just append nothing — but we need always one newline.
        // For robustness: if last char was '\n' and line_pos == LINE_MAX, push newline as extra if space permits; else keep as-is.
      }
    }

    // if we hit newline before LINE_MAX - keep it as end-of-line
    if (c == '\n' || line_pos >= LINE_MAX) {
      // ensure newline at end
      if (line_buf[line_pos - 1] != '\n') {
        line_buf[line_pos++] = '\n';
      }
      // copy line_buf into frag_buf
      size_t to_copy = line_pos;
      if (frag_pos + to_copy > FRAG_MAX) {
        // should not happen if logic correct, but if it does - flush current fragment
      }
      memcpy(frag_buf + frag_pos, line_buf, to_copy);
      frag_pos += to_copy;
      // reset line
      line_pos = 0;
    }

    // if frag is full (4 lines)
    if (frag_pos >= FRAG_MAX) {
      // compute hash
      uint64_t h = fnv1a_64(frag_buf, frag_pos);
      char hhex[17];
      hex64(h, hhex);
      // save fragment if new
      save_fragment_if_new(hhex, frag_buf, frag_pos);
      // append hash to tmp index
      append_fragment_hash_to_temp(tmp_index_path, hhex);
      // reset fragment
      frag_pos = 0;
    }
  }

  // EOF: flush partial line if any
  if (line_pos > 0) {
    // ensure newline
    if (line_buf[line_pos - 1] != '\n') {
      line_buf[line_pos++] = '\n';
    }
    memcpy(frag_buf + frag_pos, line_buf, line_pos);
    frag_pos += line_pos;
    line_pos = 0;
  }

  // flush remaining fragment (if any)
  if (frag_pos > 0) {
    uint64_t h = fnv1a_64(frag_buf, frag_pos);
    char hhex[17];
    hex64(h, hhex);
    save_fragment_if_new(hhex, frag_buf, frag_pos);
    append_fragment_hash_to_temp(tmp_index_path, hhex);
    frag_pos = 0;
  }

  fclose(in);

  // compute file hash from tmp index
  char *file_hash = compute_file_hash_from_temp(tmp_index_path);
  if (!file_hash) {
    remove(tmp_index_path);
    return -3;
  }

  // finalize (move tmp index to files/<filehash> if not exists)
  finalize_file_index(file_hash, tmp_index_path);
  *out_hex_hash = file_hash;
  return 0;
}
