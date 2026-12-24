"""Make libpiper compile against onnxruntime 1.11.1.

onnxruntime 1.11.1 is the last official release that runs on Windows 7. libpiper
uses two newer C++ API helpers:

  * Ort::Session::GetOutputNameAllocated (1.12+) - replaced with GetOutputName,
    which returns a char* the caller frees through the allocator.
  * Ort::detail::OrtRelease (not exported in 1.11) - the two manual release
    loops are skipped there; the Ort::Value destructors release the same
    handles when the vectors go out of scope.

Both edits are guarded by ORT_API_VERSION so a newer onnxruntime takes the
upstream code path unchanged. This is a marked modification of piper1-gpl
(GPL-3.0), applied by the build; it is not a fork of the repository.
"""

import pathlib
import sys

PIPER = pathlib.Path(sys.argv[1]) / "src" / "piper.cpp"
text = PIPER.read_text(encoding="utf-8")

NAMES_OLD = """    names.emplace_back(session.GetOutputNameAllocated(i, allocator).get());"""
NAMES_NEW = """#if ORT_API_VERSION >= 12
    names.emplace_back(session.GetOutputNameAllocated(i, allocator).get());
#else
    // onnxruntime 1.11: the caller frees the returned name.
    char *raw_name = session.GetOutputName(i, allocator);
    names.emplace_back(raw_name != nullptr ? raw_name : "");
    if (raw_name != nullptr) {
      allocator.Free(raw_name);
    }
#endif"""

RELEASE_OLD = """  for (auto &output_tensor : output_tensors) {
    Ort::detail::OrtRelease(output_tensor.release());
  }

  for (auto &input_tensor : input_tensors) {
    Ort::detail::OrtRelease(input_tensor.release());
  }"""
RELEASE_NEW = """#if ORT_API_VERSION >= 12
  for (auto &output_tensor : output_tensors) {
    Ort::detail::OrtRelease(output_tensor.release());
  }

  for (auto &input_tensor : input_tensors) {
    Ort::detail::OrtRelease(input_tensor.release());
  }
#endif
  // Before onnxruntime 1.12 the Ort::Value destructors release these handles
  // when the vectors leave this scope."""

for old, new, label in ((NAMES_OLD, NAMES_NEW, "output names"),
                        (RELEASE_OLD, RELEASE_NEW, "tensor release")):
    if old not in text:
        print(f"patch failed: {label} pattern not found", file=sys.stderr)
        sys.exit(1)
    text = text.replace(old, new, 1)

PIPER.write_text(text, encoding="utf-8")
print("patched libpiper for onnxruntime < 1.12")
