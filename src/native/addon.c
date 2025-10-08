// src/native/addon.c                       ///// compress_file(w->input_path, &w->result_hash);
#include <node_api.h>
#include <stdlib.h>
#include <string.h>

extern int compress_file(const char *input_path, char **out_hex_hash); // from compresser.c

#define CHECK_STATUS(env, status, msg) \
  if ((status) != napi_ok) { napi_throw_error((env), NULL, (msg)); return NULL; }

typedef struct {
  napi_env env;
  napi_async_work work;
  napi_deferred deferred;
  char *input_path; // malloc'd
  char *result_hash; // malloc'd by compress_file
  int status; // 0 ok, !=0 error code
} compress_work;

void ExecuteCompress(napi_env env, void* data) {
  compress_work* w = (compress_work*) data;
  w->status = compress_file(w->input_path, &w->result_hash!=NULL);
  // compress_file does the heavy IO & hashing
}

void CompleteCompress(napi_env env, napi_status status, void* data) {
  compress_work* w = (compress_work*) data;
  if (status != napi_ok || w->status != 0 || w->result_hash == NULL) {
    napi_value err;
    napi_create_string_utf8(env, "Compression failed", NAPI_AUTO_LENGTH, &err);
    napi_value error;
    napi_create_error(env, NULL, err, &error);
    napi_reject_deferred(env, w->deferred, error);
  } else {
    napi_value jsstr;
    napi_create_string_utf8(env, w->result_hash, NAPI_AUTO_LENGTH, &jsstr);
    napi_resolve_deferred(env, w->deferred, jsstr);
  }

  if (w->input_path) free(w->input_path);
  if (w->result_hash) free(w->result_hash);
  napi_delete_async_work(env, w->work);
  free(w);
}

static napi_value compress_file_async(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1];
  napi_status status = napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
  CHECK_STATUS(env, status, "Failed to parse arguments");

  // expect string path
  size_t path_len;
  status = napi_get_value_string_utf8(env, argv[0], NULL, 0, &path_len);
  CHECK_STATUS(env, status, "Failed to get path length");

  char *pathbuf = (char*) malloc(path_len + 1);
  status = napi_get_value_string_utf8(env, argv[0], pathbuf, path_len + 1, &path_len);
  CHECK_STATUS(env, status, "Failed to read path");

  compress_work* w = (compress_work*) malloc(sizeof(compress_work));
  memset(w, 0, sizeof(*w));
  w->env = env;
  w->input_path = pathbuf;
  w->result_hash = NULL;
  w->status = 0;

  napi_value promise;
  status = napi_create_promise(env, &w->deferred, &promise);
  CHECK_STATUS(env, status, "Failed to create promise");

  napi_value resource_name;
  napi_create_string_utf8(env, "compress_file_async", NAPI_AUTO_LENGTH, &resource_name);

  status = napi_create_async_work(env, NULL, resource_name, ExecuteCompress, CompleteCompress, w, &w->work);
  CHECK_STATUS(env, status, "Failed to create async work");

  napi_queue_async_work(env, w->work);
  return promise;
}

static napi_value Init(napi_env env, napi_value exports) {
  napi_value fn;
  napi_status status = napi_create_function(env, NULL, 0, compress_file_async, NULL, &fn);
  CHECK_STATUS(env, status, "Unable to wrap native function");
  status = napi_set_named_property(env, exports, "compressFile", fn);
  CHECK_STATUS(env, status, "Unable to populate exports");
  return exports;
}

NAPI_MODULE(NODE_GYP_MODULE_NAME, Init)
