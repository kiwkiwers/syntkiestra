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
6. Delay buffers (`ModulatedDelay`, `ModulatedAllpass`, `MultitapDelay`) are sized for the sample
   rate when `SetSamplerate` runs (in prepare, never on the audio thread) instead of fixed arrays
   for 384,000 samples. Every delay is clamped to its buffer. Memory per instance drops from
   about 67 MB to about 9 MB at 48 kHz.

7. `DSP/ModulatedAllpass.h`, `DSP/ModulatedDelay.h`: the modulation LFO uses a polynomial sine
   (`ModSin`, error about 1e-4) instead of `std::sin`. It only moves delay times by a few
   samples, so the difference is inaudible, and it was the largest single cost in the reverb.

8. `DSP/ModulatedAllpass.h`, `DSP/ModulatedDelay.h`: `ClearBuffers` also restarts the modulation
   at its first phase, so a cleared reverb always sounds the same. syntkiestra clears it when an
   export starts, which makes exports repeatable.

9. `DSP/ModulatedAllpass.h`: between two modulation updates, and away from the end of the buffer, four samples
   are worked out at a time with SSE2. The same sums in the same order: the output is identical to the last bit.

10. `DSP/ReverbChannel.h`, `DSP/DelayLine.h`, `DSP/ModulatedAllpass.h`: switches and gains have starting values,
    so setting up never reads uninitialised memory.
