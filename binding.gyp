{
  "targets": [
    {
      "target_name": "displayinfo",
      "sources": ["displayinfo.cpp"],
      "libraries": ["dxgi.lib", "shell32.lib"],
      "msvs_settings": {
        "VCCLCompilerTool": {
          "ExceptionHandling": "1",
        }
      }
    }
  ]
}
