#pragma once

#include <cstdint>

// Minimal C ABI declarations matching official k2-fsa/sherpa-onnx v2.0.3 c-api.h.
// Loaded dynamically at runtime via dlopen() so duo-kbd has zero hard link-time
// dependency on ONNX Runtime.
extern "C" {

struct SherpaOnnxOnlineTransducerModelConfig {
    const char *encoder;
    const char *decoder;
    const char *joiner;
};

struct SherpaOnnxOnlineParaformerModelConfig {
    const char *encoder;
    const char *decoder;
};

struct SherpaOnnxOnlineZipformer2CtcModelConfig {
    const char *model;
};

struct SherpaOnnxOnlineNemoCtcModelConfig {
    const char *model;
};

struct SherpaOnnxOnlineToneCtcModelConfig {
    const char *model;
};

struct SherpaOnnxOnlineModelConfig {
    SherpaOnnxOnlineTransducerModelConfig transducer;
    SherpaOnnxOnlineParaformerModelConfig paraformer;
    SherpaOnnxOnlineZipformer2CtcModelConfig zipformer2_ctc;
    const char *tokens;
    int32_t num_threads;
    const char *provider;
    int32_t debug;
    const char *model_type;
    const char *modeling_unit;
    const char *bpe_vocab;
    const char *tokens_buf;
    int32_t tokens_buf_size;
    SherpaOnnxOnlineNemoCtcModelConfig nemo_ctc;
    SherpaOnnxOnlineToneCtcModelConfig t_one_ctc;
};

struct SherpaOnnxFeatureConfig {
    int32_t sample_rate;
    int32_t feature_dim;
};

struct SherpaOnnxOnlineCtcFstDecoderConfig {
    const char *graph;
    int32_t max_active;
};

struct SherpaOnnxHomophoneReplacerConfig {
    const char *dict_dir;
    const char *lexicon;
    const char *rule_fsts;
};

struct SherpaOnnxOnlineRecognizerConfig {
    SherpaOnnxFeatureConfig feat_config;
    SherpaOnnxOnlineModelConfig model_config;
    const char *decoding_method;
    int32_t max_active_paths;
    int32_t enable_endpoint;
    float rule1_min_trailing_silence;
    float rule2_min_trailing_silence;
    float rule3_min_utterance_length;
    const char *hotwords_file;
    float hotwords_score;
    SherpaOnnxOnlineCtcFstDecoderConfig ctc_fst_decoder_config;
    const char *rule_fsts;
    const char *rule_fars;
    float blank_penalty;
    const char *hotwords_buf;
    int32_t hotwords_buf_size;
    SherpaOnnxHomophoneReplacerConfig hr;
};

struct SherpaOnnxOnlineRecognizerResult {
    const char *text;
    const char *tokens;
    const char *const *tokens_arr;
    float *timestamps;
    int32_t count;
    const char *json;
};

struct SherpaOnnxOnlineRecognizer;
struct SherpaOnnxOnlineStream;

} // extern "C"
