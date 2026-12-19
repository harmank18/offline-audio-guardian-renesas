
# Offline Audio Guardian - ML Handoff V1

## 1. Model information

Architecture: DS-CNN
Model format: TensorFlow Lite, fully INT8 quantized
Input shape: [1, 49, 10, 1]
Output classes: 12
Number of parameters: 24,332
INT8 model size: approximately 48 KB

Target hardware: STM32F407IG
Intended runtime: TensorFlow Lite Micro

## 2. Evaluation results

Dataset: Google Speech Commands v0.02
Float32 test accuracy: 90.98%
INT8 test accuracy: 90.98%

These are isolated-clip classification results, not continuous
streaming or real-world false-activation results.

## 3. Input audio specification

Sampling rate: 16 kHz
Channels: Mono
Sample format: 16-bit PCM
Input window: 1 second
Samples per inference window: 16,000

The feature extraction and normalization pipeline is specified
in FEATURE_SPEC.md.

## 4. Model input and output

Input tensor: INT8 [1, 49, 10, 1]
Output tensor: INT8 [1, 12]

Use norm.json for input/output quantization parameters.

Use labels.txt for the exact output class ordering.

## 5. Files

- kws_model_data.cc/.h: Model array for firmware integration.
- kws_int8.tflite: Original quantized model.
- norm.json: MFCC normalization and quantization parameters.
- labels.txt: Output class mapping.
- mel_filterbank_513x40.csv: Exact Mel filterbank coefficients.
- FEATURE_SPEC.md: Preprocessing specification.
- golden/: Reference audio and expected MFCC, input and output tensors.

## 6. Golden-vector verification

Before testing live microphone input, reproduce the preprocessing
and inference results for the supplied golden WAV files.

Compare:
1. Raw MFCC features.
2. Normalized and quantized model input.
3. INT8 model output.

Small differences may occur depending on numerical implementation,
but the quantized tensors should be checked carefully.

Note: The current golden directory contains seven reference clips,
not one for every class.

## 7. Current scope and limitations

This is ML Baseline V1 trained on Google Speech Commands.

The confidence threshold and temporal voting logic have not yet
been finalized or integrated.

Indian-accent adaptation, real-world noise evaluation, and
continuous-stream false-activation testing remain future work.
