# Feature and model specification (must match the firmware exactly)

Audio: 16 kHz, mono, 16-bit. Analysis window: 1 s = 16000 samples, one inference every ~0.25 s.

Per frame (49 frames per second):
1. Frame: 640 samples (40 ms), hop 320 samples (20 ms), no padding at the end.
2. Window: Hann (periodic): w[n] = 0.5 - 0.5*cos(2*pi*n/640), n = 0..639.
3. FFT size 1024 (zero-padded), power spectrum |X[k]|^2, k = 0..512 (513 bins).
4. Mel filterbank: 40 bands, 20-4000 Hz. Use mel_filterbank_513x40.npy / .csv (exact weights).
5. Log: logmel = ln(mel_energy + 1e-6).
6. DCT: mfcc[k] = (2 / sqrt(2*40)) * sum_n logmel[n] * cos(pi*k*(2n+1)/(2*40)), keep k = 0..9.
7. Normalise per coefficient: x = (mfcc - mean[k]) / std[k]   (mean/std in norm.json).
8. Quantise: q = clamp(round(x / input_scale) + input_zero_point, -128, 127)  (int8, norm.json).

Model input tensor: int8 [1, 49, 10, 1] (time-major: frame 0 first).
Model output: int8 softmax probabilities, p = (q - output_zero_point) * output_scale.
Labels (output order): _silence_, _unknown_, yes, no, up, down, left, right, on, off, stop, go

Check each stage against the files in golden/ (clip*.json has mfcc_raw, model_input_int8, model_output_int8).
