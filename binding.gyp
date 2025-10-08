{
  "targets": [
    {
      "target_name": "md-html-worker",
      "sources": [ "src/native/addon.c", "src/native/compresser.c" ],
      "cflags": ["-O3", "-std=c11"],
      "include_dirs": [
        "<!(node -p \"require('node-addon-api').include\")"
      ],
      "xcode_settings": {
        "GCC_ENABLE_CPP_EXCEPTIONS": "NO"
      },
      "msvs_settings": {
        "VCCLCompilerTool": { "ExceptionHandling": 0 }
      }
    }
  ]
}
