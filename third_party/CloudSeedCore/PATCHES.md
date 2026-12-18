# Changes made for syntkiestra

CloudSeedCore is MIT licensed (see LICENSE). Original: https://github.com/GhostNoteAudio/CloudSeedCore
Credit: Ghost Note Audio, the original authors of the Cloud Seed algorithm.

1. `RandomBuffer` writes into caller-owned arrays instead of returning `std::vector`.
   `AllpassDiffuser`, `MultitapDelay` and `ReverbChannel` keep their seed tables in fixed
   arrays. Changing decay, size or modulation on the audio thread no longer allocates.
2. `strcpy_s` replaced by `snprintf` so the code builds with GCC and Clang as well as MSVC.
3. Not a source patch but a usage rule: the late lines feed back through a FIFO whose depth
   equals the first block size processed. syntkiestra always calls the reverb in fixed
   64-sample blocks (`BUFFER_SIZE=64`), through its own FIFO, so the loop delay never changes
   when the host changes its buffer size.
4. MSVC-only `std::sinf`/`std::sqrtf`/`std::expf` calls replaced with the standard overloads.
5. `std::rand()` (used for modulation start phases) replaced with a small deterministic generator,
   so the same project renders identically every time.
