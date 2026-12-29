// Declarative option dependency table: drives obs property visible/enabled state (plugin-init.cpp)
// and pre-Init conflict neutralization (encoder_params_parser.hpp SanitizeConflicts).
// Policy: codec/RC/platform-capability gates use Hide; option/driver conflicts use Gray.
// Citations refer to docs/option-dependency-matrix.md -- update the doc first, then this table.
#pragma once

#include "common_utils.hpp"

#include <array>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

namespace qsv_rules {

enum class Op : uint8_t {
  StrEq,
  StrNe,
  StrIn,
  StrNotIn,
  IntEq,
  IntNe,
  IntGt,
  IntLt,
  FieldGt,  // opt int value > rhs option int value
  BoolIs,  // obs bool item == (num != 0)
  Feature,  // opt names a feature resolved via FeatureFn
  FeatureNot,
  Never,
};

struct Cond {
  Op op;
  const char *opt = nullptr;
  const char *a = nullptr;
  const char *b = nullptr;
  const char *c = nullptr;
  const char *d = nullptr;
  const char *e = nullptr;
  int num = 0;
  const char *rhs = nullptr;
};

constexpr Cond Is(const char *opt, const char *v) {
  return Cond{.op = Op::StrEq, .opt = opt, .a = v};
}
constexpr Cond IsNot(const char *opt, const char *v) {
  return Cond{.op = Op::StrNe, .opt = opt, .a = v};
}
constexpr Cond OneOf(const char *opt, const char *a, const char *b = nullptr,
                     const char *c = nullptr, const char *d = nullptr,
                     const char *e = nullptr) {
  return Cond{.op = Op::StrIn, .opt = opt, .a = a, .b = b, .c = c, .d = d, .e = e};
}
constexpr Cond NoneOf(const char *opt, const char *a, const char *b = nullptr,
                      const char *c = nullptr, const char *d = nullptr,
                      const char *e = nullptr) {
  return Cond{.op = Op::StrNotIn, .opt = opt, .a = a, .b = b, .c = c, .d = d, .e = e};
}
constexpr Cond IntIs(const char *opt, int n) {
  return Cond{.op = Op::IntEq, .opt = opt, .num = n};
}
constexpr Cond IntNe(const char *opt, int n) {
  return Cond{.op = Op::IntNe, .opt = opt, .num = n};
}
constexpr Cond IntOver(const char *opt, int n) {
  return Cond{.op = Op::IntGt, .opt = opt, .num = n};
}
constexpr Cond IntUnder(const char *opt, int n) {
  return Cond{.op = Op::IntLt, .opt = opt, .num = n};
}
constexpr Cond IntFieldOver(const char *opt, const char *rhs) {
  return Cond{.op = Op::FieldGt, .opt = opt, .rhs = rhs};
}
constexpr Cond BoolIs(const char *opt, bool v) {
  return Cond{.op = Op::BoolIs, .opt = opt, .num = v ? 1 : 0};
}
constexpr Cond Feat(const char *feature) {
  return Cond{.op = Op::Feature, .opt = feature};
}
constexpr Cond FeatNot(const char *feature) {
  return Cond{.op = Op::FeatureNot, .opt = feature};
}
constexpr Cond Never() { return Cond{.op = Op::Never}; }

// Whole-session predicate via FeatureFn (not a per-codec capability): true for texture-import
// sessions. Usable-state rows (conflict=false) must hold in the usable state.
constexpr Cond TextureEncode() { return Cond{.op = Op::Feature, .opt = "texture_encode"}; }

enum class Action : uint8_t { Hide, Gray };

// codec_enum is { AVC, AV1, HEVC, VP9 } (common_utils.hpp); pin it here so a
// re-order breaks the build instead of silently corrupting the masks.
static_assert(QSV_CODEC_AVC == 0 && QSV_CODEC_AV1 == 1 &&
                  QSV_CODEC_HEVC == 2 && QSV_CODEC_VP9 == 3,
              "codec_enum layout changed, revisit kCodecs* below");

constexpr uint8_t CodecBit(enum codec_enum Codec) {
  return static_cast<uint8_t>(1u << static_cast<unsigned>(Codec));
}
inline constexpr uint8_t kCodecsAll = 0;
inline constexpr uint8_t kAVC = CodecBit(QSV_CODEC_AVC);
inline constexpr uint8_t kAV1 = CodecBit(QSV_CODEC_AV1);
inline constexpr uint8_t kHEVC = CodecBit(QSV_CODEC_HEVC);
inline constexpr uint8_t kVP9 = CodecBit(QSV_CODEC_VP9);
inline constexpr uint8_t kNoVP9 = static_cast<uint8_t>(kAVC | kAV1 | kHEVC);
inline constexpr uint8_t kNoAVC = static_cast<uint8_t>(kAV1 | kHEVC | kVP9);

// Compile-time spec; flattened into kRuleTables and never emitted
struct RuleSpec {
  const char *option;
  uint8_t codecs;  // codec bitmask, 0 = all codecs
  Action action;
  const char *neutral;  // SanitizeConflicts value (nullptr = none)
  const char *reason;  // locale key appended to "?" tooltip while grayed (nullptr = none)
  bool conflict;  // false: usable when ALL conds hold; true: broken when ALL conds hold
  std::array<Cond, 6> conds;
  uint8_t nconds;
};

template <typename... Cs>
  requires(sizeof...(Cs) <= 6 && (std::is_same_v<Cs, Cond> && ...))
consteval RuleSpec MakeRule(const char *option, uint8_t codecs, Action action,
                            const char *neutral, Cs... conds) {
  return RuleSpec{.option = option,
                  .codecs = codecs,
                  .action = action,
                  .neutral = neutral,
                  .reason = nullptr,
                  .conflict = false,
                  .conds = {conds...},
                  .nconds = static_cast<uint8_t>(sizeof...(conds))};
}

consteval RuleSpec WithReason(RuleSpec R, const char *reason) {
  R.reason = reason;
  return R;
}

// Flip conds to BROKEN state (needed when usable state is an OR of alternatives)
consteval RuleSpec WithConflict(RuleSpec R) {
  R.conflict = true;
  return R;
}

// Gray an EncTools option on AVC frame-import sessions (evidence in kRuleSpecs block below).
#define ETEXTURE_RULES(Opt)                                                    \
  WithReason(MakeRule(Opt, kAVC, Action::Gray, nullptr, TextureEncode()),      \
             "RuleReason_ETFrameImport")

// HEVC/AV1 silently ignores Enctools config unless LookAheadDepth > 0 (AVC has
// no such gate). No Is("enctools", "ON") term: gating the master switch on its
// own ON value would circularly lock it OFF (G26 already hides children at OFF).
#define ELA_UNAVAILABLE_RULES(Opt)                                             \
  WithReason(MakeRule(Opt, static_cast<uint8_t>(kHEVC | kAV1), Action::Gray,    \
                      nullptr, Is("lookahead", "HQ")),                         \
             "RuleReason_ETNoLookahead")

// Edit rows here; scripts locate kRuleSpecs by name. Flattened into kRuleTables below.
inline constexpr RuleSpec kRuleSpecs[] = {
    MakeRule("bitrate", kCodecsAll, Action::Hide, nullptr,
             NoneOf("rate_control", "CQP", "ICQ")),
    // MaxKbps is consumed by VBR/VCM/QVBR (defaults + level calc,
    // h264_enc_common_hw.cpp:6032-6044,430-441); AVC AVBR drops it on
    // write-back and CBR only defaults it to target when unset.
    MakeRule("max_bitrate", kCodecsAll, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "VCM", "QVBR")),
    MakeRule("accuracy", kCodecsAll, Action::Hide, nullptr,
             Is("rate_control", "AVBR")),
    MakeRule("convergence", kCodecsAll, Action::Hide, nullptr,
             Is("rate_control", "AVBR")),
    MakeRule("qvbr_quality", kCodecsAll, Action::Hide, nullptr,
             Is("rate_control", "QVBR")),
    MakeRule("icq_quality", kCodecsAll, Action::Hide, nullptr,
             Is("rate_control", "ICQ")),
    MakeRule("buffer_size", kCodecsAll, Action::Hide, nullptr,
             NoneOf("rate_control", "CQP", "ICQ")),
    MakeRule("min_qp", kNoVP9, Action::Hide, nullptr,
             NoneOf("rate_control", "CQP", "ICQ")),
    MakeRule("max_qp", kNoVP9, Action::Hide, nullptr,
             NoneOf("rate_control", "CQP", "ICQ")),

    MakeRule("cqp_separate_ipb", kCodecsAll, Action::Hide, nullptr,
             Is("rate_control", "CQP")),
    // CQP separate-IPB children (BoolIs: obs bool items never match string compares)
    MakeRule("qpi", kCodecsAll, Action::Hide, nullptr,
             Is("rate_control", "CQP"), BoolIs("cqp_separate_ipb", true)),
    MakeRule("qpp", kCodecsAll, Action::Hide, nullptr,
             Is("rate_control", "CQP"), BoolIs("cqp_separate_ipb", true)),
    MakeRule("qpb", kCodecsAll, Action::Hide, nullptr,
             Is("rate_control", "CQP"), BoolIs("cqp_separate_ipb", true)),
    MakeRule("cqp", kCodecsAll, Action::Hide, nullptr,
             Is("rate_control", "CQP"), BoolIs("cqp_separate_ipb", false)),

    // num_ref_frame is mirrored to max(P, BL0, BL1) via ParamsVisibilityModifier
    // so num_ref_frame-based rules still see the effective DPB size.
    MakeRule("num_ref_frame", kCodecsAll, Action::Hide, nullptr,
             BoolIs("ref_active_precise", false)),
    MakeRule("ref_active_pl0", kCodecsAll, Action::Hide, nullptr,
             BoolIs("ref_active_precise", true)),
    MakeRule("ref_active_bl0", kCodecsAll, Action::Hide, nullptr,
             BoolIs("ref_active_precise", true)),
    MakeRule("ref_active_bl1", kCodecsAll, Action::Hide, nullptr,
             BoolIs("ref_active_precise", true)),

    // HRD conformance only exists on HRD-capable BRC modes; AVC additionally
    // force-offs NalHrd under AVBR (h264_enc_common_hw.cpp:3339-3351, only
    // CBR/VBR/QVBR/LA_HRD/VCM allowed).  LowDelayHrd also needs an HRD switch
    // ON (runtime forces both off).  HEVC only blocks CQP/ICQ
    // (hevcehw_base_legacy.cpp:3746-3763); AVBR doesn't exist there, so the
    // shared row can include it safely.
    MakeRule("hrd_conformance", kCodecsAll, Action::Hide, "OFF",
             NoneOf("rate_control", "CQP", "ICQ", "AVBR")),
    MakeRule("low_delay_hrd", kCodecsAll, Action::Hide, "OFF",
             NoneOf("rate_control", "CQP", "ICQ"),
             OneOf("hrd_conformance", "ON", "AUTO")),
    // LowDelayBRC only on VBR-ish modes.  On AVC/HEVC the runtime forces
    // GopRefDist=1 and drops the sliding window (conflicts with B-frames and
    // lookahead); AV1's TCBRC has no such coupling (av1ehw_base_general.cpp:4372-4376).
    MakeRule("low_delay_brc", kCodecsAll, Action::Hide, "OFF",
             OneOf("rate_control", "VBR", "VCM", "QVBR")),
    WithReason(MakeRule("low_delay_brc", static_cast<uint8_t>(kAVC | kHEVC),
                        Action::Gray, "OFF", IntIs("b_frames", 0),
                        Is("lookahead", "OFF")),
               "RuleReason_LowDelayBRC"),

    // MBBRC: hidden on CQP/VCM (no BRC to shape; the runtime merely defaults
    // UNKNOWN to OFF there, h264_enc_common_hw.cpp:6205-6215 -- no explicit
    // force-off, so the Hide is plugin tightening); on AVC the ICQ/QVBR
    // paths force it ON regardless of the user value. h264_enc_common_hw.cpp:3946-3953
    MakeRule("mbbrc", kCodecsAll, Action::Hide, "OFF",
             NoneOf("rate_control", "CQP", "VCM")),
    WithReason(MakeRule("mbbrc", kAVC, Action::Gray, nullptr,
                        NoneOf("rate_control", "ICQ", "QVBR")),
               "RuleReason_MBBRC"),

    // MaxFrameSize survival: AVC clears under CBR/CQP (h264_enc_common_hw.cpp:752-760, GAME_STREAMING
    // wipe :796-804); HEVC keeps VBR/QVBR (hevcehw_base_max_frame_size.cpp:57-85); AV1 keeps VBR only
    // (TCBRC avg frame size bound, av1ehw_base_general.cpp:2752-2756, av1ehw_base_max_frame_size.cpp:53-85);
    // VP9 ignores it.
    MakeRule("max_frame_size_mode", kAVC, Action::Hide, nullptr,
             NoneOf("rate_control", "CQP", "CBR")),
    MakeRule("max_frame_size_mode", kHEVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "QVBR")),
    MakeRule("max_frame_size_mode", kAV1, Action::Hide, nullptr,
             Is("rate_control", "VBR")),
    MakeRule("max_frame_size_mode", kVP9, Action::Hide, nullptr, Never()),
    WithReason(MakeRule("max_frame_size_mode", kAVC, Action::Gray, nullptr,
                        IsNot("scenario_info", "GAME_STREAMING")),
               "RuleReason_GSMaxFrame"),
    MakeRule("max_frame_size_all", kAVC, Action::Hide, nullptr,
             NoneOf("rate_control", "CQP", "CBR"),
             Is("max_frame_size_mode", "all")),
    MakeRule("max_frame_size_all", kHEVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "QVBR"),
             Is("max_frame_size_mode", "all")),
    MakeRule("max_frame_size_all", kAV1, Action::Hide, nullptr,
             Is("rate_control", "VBR"),
             Is("max_frame_size_mode", "all")),
    MakeRule("max_frame_size_all", kVP9, Action::Hide, nullptr, Never()),
    WithReason(MakeRule("max_frame_size_all", kAVC, Action::Gray, nullptr,
                        IsNot("scenario_info", "GAME_STREAMING")),
               "RuleReason_GSMaxFrame"),
    MakeRule("max_frame_size_i", kAVC, Action::Hide, nullptr,
             NoneOf("rate_control", "CQP", "CBR"),
             Is("max_frame_size_mode", "per_type")),
    MakeRule("max_frame_size_i", kHEVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "QVBR"),
             Is("max_frame_size_mode", "per_type")),
    MakeRule("max_frame_size_i", kAV1, Action::Hide, nullptr,
             Is("rate_control", "VBR"),
             Is("max_frame_size_mode", "per_type")),
    MakeRule("max_frame_size_i", kVP9, Action::Hide, nullptr, Never()),
    WithReason(MakeRule("max_frame_size_i", kAVC, Action::Gray, nullptr,
                        IsNot("scenario_info", "GAME_STREAMING")),
               "RuleReason_GSMaxFrame"),
    MakeRule("max_frame_size_p", kAVC, Action::Hide, nullptr,
             NoneOf("rate_control", "CQP", "CBR"),
             Is("max_frame_size_mode", "per_type")),
    MakeRule("max_frame_size_p", kHEVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "QVBR"),
             Is("max_frame_size_mode", "per_type")),
    MakeRule("max_frame_size_p", kAV1, Action::Hide, nullptr,
             Is("rate_control", "VBR"),
             Is("max_frame_size_mode", "per_type")),
    MakeRule("max_frame_size_p", kVP9, Action::Hide, nullptr, Never()),
    WithReason(MakeRule("max_frame_size_p", kAVC, Action::Gray, nullptr,
                        IsNot("scenario_info", "GAME_STREAMING")),
               "RuleReason_GSMaxFrame"),

    // SkipFrame is only dropped by runtime when DDI lacks support AND RC != CQP (CQP exempt,
    // h264_enc_common_hw.cpp:4588). B-frames: VCM is IPPP-only (GRD=1, h264_enc_common_hw.cpp:4211-4215);
    // AdaptiveI/B need EncTools/ExtBRC-SCD and are suppressed by GOP_STRICT (h264_enc_common_hw.cpp:4777-4825).
    MakeRule("b_frames", kNoVP9, Action::Hide, nullptr,
             IsNot("rate_control", "VCM")),
    MakeRule("adaptive_b", kNoVP9, Action::Hide, nullptr,
             IsNot("rate_control", "VCM")),
    WithReason(MakeRule("adaptive_b", kNoVP9, Action::Gray, nullptr,
                        Is("enctools", "ON"), IsNot("gop_opt_flag", "STRICT")),
               "RuleReason_AdaptiveIPB"),
    WithReason(MakeRule("adaptive_i", kNoVP9, Action::Gray, nullptr,
                        Is("enctools", "ON"), IsNot("gop_opt_flag", "STRICT")),
               "RuleReason_AdaptiveIPB"),
    // The CO2 AdaptiveI/B values feed the same EncTools whitelist (copied
    // into the config, hevcehw_base_enctools.cpp:35-63, then clipped by
    // supportedConfig -- mfx_enctools_common.cpp:259-263), so the GRD gate
    // applies here too -- but only while the master switch is ON; with
    // enctools OFF the ExtBRC-SCD path stays intact.  Six conds == the cap.
    WithConflict(WithReason(MakeRule("adaptive_i", kNoVP9, Action::Gray,
                                     nullptr, Is("enctools", "ON"),
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),
    WithConflict(WithReason(MakeRule("adaptive_b", kNoVP9, Action::Gray,
                                     nullptr, Is("enctools", "ON"),
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),

    // B-Pyramid is force-disabled by the runtime when GopRefDist < 3, i.e.
    // the CONFLICT state is 0 < b_frames < 2.  h264_enc_common_hw.cpp:3227
    WithConflict(WithReason(MakeRule("p_pyramid", kAVC, Action::Gray, nullptr,
                                     IntOver("b_frames", 0),
                                     IntUnder("b_frames", 2)),
                            "RuleReason_BPyramid")),

    // Lookahead: AVC on CBR/VBR/ICQ (VBR/ICQ promoted to LA RC, CBR uses EncTools LAGS). HEVC/AV1 hardware
    // EncTools LA needs GS scenario (LPLA) or SW LA (GRD in {2,4,8,16} + ExtBRC + UNKNOWN,
    // hevcehw_base_enctools.cpp:272-285), plus LowPower=ON in plugin (enforced by conflict row below).
    MakeRule("lookahead", kAVC, Action::Hide, "OFF",
             OneOf("rate_control", "CBR", "VBR", "ICQ")),
    // AVC lookahead rides the LA rate-control variants, and on a pre-DG2 VME
    // platform with LowPower=ON the runtime REJECTS them outright
    // (h264_enc_common_hw.cpp:2292-2315 zeroes RateControlMethod; only DG2+
    // demotes LA/LA_HRD->VBR, LA_ICQ->ICQ, platform_caps.h:132-135).  Gray
    // the switch there; the DG2+ demotion stays driver-side (silent WRN).
    WithConflict(WithReason(MakeRule("lookahead", kAVC, Action::Gray, "OFF",
                                     Is("low_power", "ON"),
                                     FeatNot("lp_b_frames"),
                                     IsNot("lookahead", "OFF")),
                            "RuleReason_LALowPower")),
    // HEVC/AV1: visible on CBR/VBR (GS/LPLA hardware EncTools) and on
    // ICQ/CQP/QVBR (SCD pre-enc route feeding the Enctools config -- the LPLA
    // bLA gate is CBR/VBR-only, so the GS force is skipped there and the
    // user's scenario stands).  AVBR doesn't exist for HEVC/AV1.
    MakeRule("lookahead", static_cast<uint8_t>(kHEVC | kAV1), Action::Hide,
             "OFF",
             OneOf("rate_control", "CBR", "VBR", "ICQ", "QVBR", "CQP"),
             Feat("enc_tools")),
    // LowPower coupling is GS/LPLA-specific (the -15 without it was observed
    // on the GAME_STREAMING route): scope the gray to CBR/VBR so the ICQ SCD
    // route (explicit Enctools config, non-GS scenario, probe-proven clean
    // with LowPower=OFF) keeps the switch usable.
    WithConflict(WithReason(
        MakeRule("lookahead", static_cast<uint8_t>(kHEVC | kAV1), Action::Gray,
                 nullptr, IsNot("low_power", "ON"), IsNot("lookahead", "OFF"),
                 OneOf("rate_control", "CBR", "VBR")),
        "RuleReason_LALowPower")),
    // LookAheadDS is AVC-only (mfxExtCodingOptionDDI); HEVC/AV1 pick the LA
    // scale internally, VP9 has none.  Sub-option of the lookahead switch -> Hide.
    MakeRule("lookahead_ds", kAVC, Action::Hide, nullptr,
             Is("lookahead", "HQ")),
    MakeRule("lookahead_ds", kNoAVC, Action::Hide, nullptr, Never()),
    MakeRule("la_depth", kCodecsAll, Action::Hide, nullptr,
             Is("lookahead", "HQ")),
    // HEVC/AV1 GS/LPLA lookahead dies with LowPower != ON (AVC VME LA has no such tie).
    WithConflict(WithReason(
        MakeRule("la_depth", static_cast<uint8_t>(kHEVC | kAV1), Action::Gray,
                 nullptr, IsNot("low_power", "ON"),
                 OneOf("rate_control", "CBR", "VBR")),
        "RuleReason_LALowPower")),

    MakeRule("lookahead", kVP9, Action::Hide, "OFF", Never()),
    MakeRule("min_qp", kVP9, Action::Hide, nullptr, Never()),
    MakeRule("max_qp", kVP9, Action::Hide, nullptr, Never()),

    // EncTools master switch: children Hide, peer gates Gray. Config children need Windows (mfxExtEncToolsConfig
    // attached on Windows only). AVC whitelist CBR/VBR/AVBR/QVBR (ICQ promotes to LA_ICQ killing ET BRC; frame-import
    // AVC EncTools fails -16). HEVC/AV1 also allow ICQ/CQP/QVBR via SCD pre-enc (no RC gate except non-GS,
    // mfx_enctools_common.cpp:208; GRD whitelist :259-267; probe_adb 2026-10-31 HEVC ICQ + AdaptiveB clean).
    // CBR/VBR-only children (BRC/BufferHints/MBQP/CQM) stay grayed by their own rows.
    MakeRule("enctools", kAVC, Action::Hide, nullptr,
             NoneOf("rate_control", "CQP", "ICQ", "VCM"),
             Feat("enc_tools_config")),
    MakeRule("enctools", static_cast<uint8_t>(kHEVC | kAV1), Action::Hide, nullptr,
             NoneOf("rate_control", "VCM"),
             Feat("enc_tools_config")),
    MakeRule("enc_tools_scene_change", kNoVP9, Action::Hide, nullptr,
             Is("enctools", "ON"), Feat("enc_tools_config")),
    MakeRule("enc_tools_adaptive_ref_p", kNoVP9, Action::Hide, nullptr,
             Is("enctools", "ON"), Feat("enc_tools_config")),
    MakeRule("enc_tools_adaptive_ref_b", kNoVP9, Action::Hide, nullptr,
             Is("enctools", "ON"), Feat("enc_tools_config")),
    MakeRule("enc_tools_adaptive_ltr", kNoVP9, Action::Hide, nullptr,
             Is("enctools", "ON"), Feat("enc_tools_config")),
    MakeRule("enc_tools_adaptive_pyramid_quant_p", kNoVP9, Action::Hide,
             nullptr, Is("enctools", "ON"), Feat("enc_tools_config")),
    MakeRule("enc_tools_adaptive_pyramid_quant_b", kNoVP9, Action::Hide,
             nullptr, Is("enctools", "ON"), Feat("enc_tools_config")),
    MakeRule("enc_tools_adaptive_mbqp", kNoVP9, Action::Hide, nullptr,
             Is("enctools", "ON"), Feat("enc_tools_config")),
    MakeRule("enc_tools_brc_buffer_hints", kNoVP9, Action::Hide, nullptr,
             Is("enctools", "ON"), Feat("enc_tools_config")),
    MakeRule("enc_tools_brc", kNoVP9, Action::Hide, nullptr,
             Is("enctools", "ON"), Feat("enc_tools_config")),
    MakeRule("enc_tools_saliency_map_hint", kNoVP9, Action::Hide, nullptr,
             Is("enctools", "ON"), Feat("enc_tools_config")),
    // Runtime supportedConfig whitelist (mfx_enctools_common.cpp:253-277, hevcehw_base_enctools.cpp:186-196):
    // BRC is CBR/VBR-only; BufferHints/MBQP need LA depth > GRD (MBQP also MBBRC); HEVC blocks adaptive-ref at
    // TU7/GOP_STRICT. b_frames>0 on adaptive_ref_b is a semantic proxy (no B frames -> nothing to adapt).
    WithReason(MakeRule("enc_tools_brc", kNoVP9, Action::Gray, nullptr,
                        OneOf("rate_control", "CBR", "VBR")),
               "RuleReason_ETBRC"),
    WithReason(MakeRule("enc_tools_brc_buffer_hints", kNoVP9, Action::Gray,
                        nullptr, OneOf("rate_control", "CBR", "VBR"),
                        IntFieldOver("la_depth", "b_frames")),
               "RuleReason_ETBufferHints"),
    WithReason(MakeRule("enc_tools_adaptive_mbqp", kNoVP9, Action::Gray,
                        nullptr, OneOf("rate_control", "CBR", "VBR"),
                        IntFieldOver("la_depth", "b_frames"),
                        IsNot("mbbrc", "OFF")),
               "RuleReason_ETMBQP"),
    WithReason(MakeRule("enc_tools_adaptive_ref_b", kNoVP9, Action::Gray,
                        nullptr, IntOver("b_frames", 0)),
               "RuleReason_ETRefB"),
    // AVC LA promotes VBR/ICQ to LA RC (encoder-internal.cpp:2953-2967), breaking the Enctools BRC consumer's
    // CBR/VBR requirement: BRC flag is silently dropped and AdaptiveMBQP falls back to MBQPMode_None. CBR unaffected.
    WithConflict(WithReason(MakeRule("enc_tools_brc", kAVC, Action::Gray,
                                     nullptr, Is("lookahead", "HQ"),
                                     OneOf("rate_control", "VBR", "ICQ")),
                            "RuleReason_ETBRCLaPromoted")),
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_mbqp", kAVC,
                                     Action::Gray, nullptr,
                                     Is("lookahead", "HQ"),
                                     OneOf("rate_control", "VBR", "ICQ")),
                            "RuleReason_ETBRCLaPromoted")),
    // AV1: adaptive reference is disabled in EVERY scenario -- the SW path
    // force-offs it ("not supported for now",
    // av1ehw_base_enctools.cpp:344-347) and CorrectVideoParams gates it with a
    // hardwired `bAdaptiveRef = false` (av1ehw_base_enctools.cpp:391).
    WithReason(MakeRule("enc_tools_adaptive_ref_p", kAV1, Action::Gray,
                        nullptr, Never()),
               "RuleReason_AV1Ref"),
    WithReason(MakeRule("enc_tools_adaptive_ref_b", kAV1, Action::Gray,
                        nullptr, Never()),
               "RuleReason_AV1Ref"),
    // HEVC IsAdaptiveRefAllowed: TargetUsage != 7 AND not GOP_STRICT
    // (hevcehw_base_enctools.cpp:186-196).
    WithReason(MakeRule("enc_tools_adaptive_ref_p", kHEVC, Action::Gray,
                        nullptr, IsNot("target_usage", "TU7 (Veryfast)"),
                        IsNot("target_usage", "Fastest (TU6-TU7)"),
                        IsNot("gop_opt_flag", "STRICT")),
               "RuleReason_ETTU7"),
    WithReason(MakeRule("enc_tools_adaptive_ref_b", kHEVC, Action::Gray,
                        nullptr, IsNot("target_usage", "TU7 (Veryfast)"),
                        IsNot("target_usage", "Fastest (TU6-TU7)"),
                        IsNot("gop_opt_flag", "STRICT")),
               "RuleReason_ETTU7"),
    // IsAdaptiveRefAllowed also blocks when NumRefActiveP[0]==1 or
    // (GopRefDist>1 && NumRefActiveBL0[0]==1).  The plugin fills
    // CO3.NumRefActive* with num_ref_frame (encoder-internal.cpp:3370-3375),
    // so num_ref_frame=1 triggers the gate; the 0 (auto) default fills 0
    // and passes.  hevcehw_base_enctools.cpp:186-196
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_ref_p", kHEVC,
                                     Action::Gray, nullptr,
                                     IntIs("num_ref_frame", 1)),
                            "RuleReason_ETRefActive")),
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_ref_b", kHEVC,
                                     Action::Gray, nullptr,
                                     IntIs("num_ref_frame", 1)),
                            "RuleReason_ETRefActive")),
    // AV1 force-offs PyramidQuantB without B frames (bHasB gate,
    // av1ehw_base_enctools.cpp:383,396); HEVC has no such gate -- its
    // whitelist passes GRD=1, the toggle just no-ops.
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_pyramid_quant_b", kAV1,
                                     Action::Gray, nullptr,
                                     IntIs("b_frames", 0)),
                            "RuleReason_ETRefB")),
    // Gates per hevcehw_base_enctools.cpp:466 and av1ehw_base_enctools.cpp:392,401.
    WithReason(MakeRule("enc_tools_adaptive_ltr",
                        static_cast<uint8_t>(kHEVC | kAV1), Action::Gray,
                        nullptr, IsNot("gop_opt_flag", "STRICT")),
               "RuleReason_ETSTRICT"),
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_ltr", kHEVC,
                                     Action::Gray, nullptr,
                                     IntIs("num_ref_frame", 1)),
                            "RuleReason_ETRefActive")),
    WithReason(MakeRule("enc_tools_adaptive_ltr", kHEVC, Action::Gray, nullptr,
                        IsNot("target_usage", "TU7 (Veryfast)"),
                        IsNot("target_usage", "Fastest (TU6-TU7)")),
               "RuleReason_ETTU7"),
    // Non-GS EncTools whitelist needs GRD in {1,2,4,8,16} (mfx_enctools_common.cpp:259-263), i.e. b_frames in
    // {0,1,3,7,15} (GRD = b_frames+1). Other values silently kill whitelisted sub-features. Conflict: gray when
    // b_frames > 0 outside set. (BRC is outside GRD gate; saliency hint rides perc-enc prefilter, both exempt.)
    WithConflict(WithReason(MakeRule("enc_tools_scene_change", kNoVP9,
                                     Action::Gray, nullptr,
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_ref_p", kNoVP9,
                                     Action::Gray, nullptr,
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_ref_b", kNoVP9,
                                     Action::Gray, nullptr,
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_ltr", kNoVP9,
                                     Action::Gray, nullptr,
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_pyramid_quant_p",
                                     kNoVP9, Action::Gray, nullptr,
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_pyramid_quant_b",
                                     kNoVP9, Action::Gray, nullptr,
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),
    WithConflict(WithReason(MakeRule("enc_tools_adaptive_mbqp", kNoVP9,
                                     Action::Gray, nullptr,
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),
    WithConflict(WithReason(MakeRule("enc_tools_brc_buffer_hints", kNoVP9,
                                     Action::Gray, nullptr,
                                     IntOver("b_frames", 0),
                                     IntNe("b_frames", 1),
                                     IntNe("b_frames", 3),
                                     IntNe("b_frames", 7),
                                     IntNe("b_frames", 15)),
                            "RuleReason_ETGOP")),

    // AVC + EncTools on a FRAME-IMPORT session (OBS not on Intel GPU, or non-AUTO Select GPU) always fails
    // MFXVideoENCODE_Init with -16 (MFX_ERR_UNDEFINED_BEHAVIOR), even with all-UNKNOWN config.
    // Probes: probe_etbrc.cpp (-16 with buffer, 5 without), probe_etm.cpp (HEVC fine on same session),
    // probe_inject.cpp (ETED/ETEA injection no help). Cause: runtime fills MFX_EXTBUFF_ENCTOOLS_DEVICE from session
    // D3D11 handle (mfx_h264_encode_hw.cpp:1246-1257); frame-import has no D3D11 device (GetHandle NOT_FOUND,
    // SetHandle -16). Gray (not Hide) keeps control and its reason visible.
    ETEXTURE_RULES("enctools"),
    ETEXTURE_RULES("enc_tools_scene_change"),
    ETEXTURE_RULES("enc_tools_adaptive_ref_p"),
    ETEXTURE_RULES("enc_tools_adaptive_ref_b"),
    ETEXTURE_RULES("enc_tools_adaptive_ltr"),
    ETEXTURE_RULES("enc_tools_adaptive_pyramid_quant_p"),
    ETEXTURE_RULES("enc_tools_adaptive_pyramid_quant_b"),
    ETEXTURE_RULES("enc_tools_adaptive_mbqp"),
    ETEXTURE_RULES("enc_tools_brc_buffer_hints"),
    ETEXTURE_RULES("enc_tools_brc"),
    ETEXTURE_RULES("enc_tools_saliency_map_hint"),

    // HEVC/AV1 need the lookahead actually running for Enctools to be consumed
    // at all (see ELA_UNAVAILABLE_RULES).  enc_tools_brc_buffer_hints and
    // enc_tools_adaptive_mbqp already carry their own depth-vs-b_frames
    // condition, so they only need the master switch here.
    ELA_UNAVAILABLE_RULES("enctools"),
    ELA_UNAVAILABLE_RULES("enc_tools_scene_change"),
    ELA_UNAVAILABLE_RULES("enc_tools_adaptive_ref_p"),
    ELA_UNAVAILABLE_RULES("enc_tools_adaptive_ref_b"),
    ELA_UNAVAILABLE_RULES("enc_tools_adaptive_ltr"),
    ELA_UNAVAILABLE_RULES("enc_tools_adaptive_pyramid_quant_p"),
    ELA_UNAVAILABLE_RULES("enc_tools_adaptive_pyramid_quant_b"),
    ELA_UNAVAILABLE_RULES("enc_tools_brc"),
    ELA_UNAVAILABLE_RULES("enc_tools_saliency_map_hint"),

    // intra refresh x B-frames is a hard mutex (runtime zeroes IntRefType); AVC
    // also needs NumRefFrame <= 1; VDEnc only does HORIZONTAL refresh.
    // h264_enc_common_hw.cpp:4283-4306, hevcehw_base_legacy.cpp:3874
    WithReason(MakeRule("intra_ref_encoding", kAVC, Action::Gray, "OFF",
                        IntIs("b_frames", 0), IntUnder("num_ref_frame", 2)),
               "RuleReason_IntRef"),
    WithReason(MakeRule("intra_ref_encoding", kHEVC, Action::Gray, "OFF",
                        IntIs("b_frames", 0)),
               "RuleReason_IntRef"),
    MakeRule("intra_ref_type", kNoVP9, Action::Hide, nullptr,
             Is("intra_ref_encoding", "ON")),
    // No LowPower gray row: runtime only clips SLICE->HORIZONTAL (h264_enc_common_hw.cpp:4283-4288) and UI
    // offers VERTICAL/HORIZONTAL which pass on VDEnc (hevcehw_base_legacy.cpp:3853-3855). AV1 has no intra refresh.
    MakeRule("intra_ref_cycle_size", kNoVP9, Action::Hide, nullptr,
             Is("intra_ref_encoding", "ON")),
    MakeRule("intra_ref_qp_delta", kNoVP9, Action::Hide, nullptr,
             Is("intra_ref_encoding", "ON")),

    MakeRule("detail", kCodecsAll, Action::Hide, nullptr, Is("vpp", "ON")),
    MakeRule("detail_factor", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Is("detail", "ON")),
    MakeRule("denoise_mode", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON")),
    MakeRule("denoise_strength", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), OneOf("denoise_mode", "MANUAL | PRE ENCODE",
                                    "MANUAL | POST ENCODE")),
    MakeRule("scaling_mode", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON")),
    MakeRule("vpp_out_width", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), IsNot("scaling_mode", "OFF")),
    MakeRule("vpp_out_height", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), IsNot("scaling_mode", "OFF")),
    MakeRule("image_stab_mode", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Feat("vpp_image_stab")),
    MakeRule("perc_enc_prefilter", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Feat("vpp_percenc")),
    MakeRule("vpp_procamp", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON")),
    MakeRule("vpp_procamp_brightness", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Is("vpp_procamp", "ON")),
    MakeRule("vpp_procamp_contrast", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Is("vpp_procamp", "ON")),
    MakeRule("vpp_procamp_hue", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Is("vpp_procamp", "ON")),
    MakeRule("vpp_procamp_saturation", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Is("vpp_procamp", "ON")),
    MakeRule("vpp_rotation", kCodecsAll, Action::Hide, "OFF",
             Is("vpp", "ON"), Feat("vpp_rotation")),
    MakeRule("vpp_mirroring", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Feat("vpp_mirror")),
    MakeRule("vpp_frc", kCodecsAll, Action::Hide, nullptr, Is("vpp", "ON"),
             Feat("vpp_frc")),
    MakeRule("vpp_frc_out_fps", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Feat("vpp_frc"), IsNot("vpp_frc", "OFF")),
    // MCTF CM kernels only ship for Gen12-LP (feature resolver checks the
    // platform window incl. the ADL-N special case).
    MakeRule("vpp_mctf", kCodecsAll, Action::Hide, "OFF", Is("vpp", "ON"),
             Feat("vpp_mctf")),
    MakeRule("vpp_mctf_strength", kCodecsAll, Action::Hide, nullptr,
             Is("vpp", "ON"), Feat("vpp_mctf"), Is("vpp_mctf", "ON")),

    MakeRule("mv_cost_scaling_factor", kAVC, Action::Hide, nullptr,
             Is("global_motion_bias_adjustment", "ON")),
    // Trellis has no runtime LowPower gate (h264_enc_common_hw.cpp:1439 is SetLowPowerDefault, :4394-4398 commented
    // out); only platform floor applies (SNB lacks trellis). Must use positive Feat (FeatNot would invert the gate).
    MakeRule("trellis", kAVC, Action::Hide, nullptr, Feat("trellis")),
    // AdaptiveCQM is only supported for GAME_STREAMING/REMOTE_GAMING on VDEnc;
    // the runtime force-disables it otherwise.
    // h264_enc_common_hw.cpp:5500-5503,6181-6187
    WithReason(MakeRule("adaptive_cqm", kAVC, Action::Gray, nullptr,
                        Is("low_power", "ON"),
                        OneOf("scenario_info", "GAME_STREAMING",
                              "REMOTE_GAMING")),
               "RuleReason_AdaptiveCQM"),
    // quant matrix rewrite only applies on VBR/ICQ today (RC-driven -> Hide;
    // the runtime itself does not gate it per RC).  Custom cascade -> Gray.
    MakeRule("quant_matrix", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ")),
    MakeRule("chroma_qp_offset", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ")),
    MakeRule("qm_granularity", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom")),
    MakeRule("qm_4x4", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntUnder("qm_granularity", 1)),
    MakeRule("qm_8x8", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntUnder("qm_granularity", 1)),
    MakeRule("qm_i4", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntIs("qm_granularity", 1)),
    MakeRule("qm_p4", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntIs("qm_granularity", 1)),
    MakeRule("qm_i8", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntIs("qm_granularity", 1)),
    MakeRule("qm_p8", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntIs("qm_granularity", 1)),
    MakeRule("qm_i4y", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntOver("qm_granularity", 1)),
    MakeRule("qm_p4y", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntOver("qm_granularity", 1)),
    MakeRule("qm_i8y", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntOver("qm_granularity", 1)),
    MakeRule("qm_p8y", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntOver("qm_granularity", 1)),
    MakeRule("qm_ci4", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntOver("qm_granularity", 1)),
    MakeRule("qm_cp4", kAVC, Action::Hide, nullptr,
             OneOf("rate_control", "VBR", "ICQ"),
             Is("quant_matrix", "custom"), IntOver("qm_granularity", 1)),

    // HEVC: WeightedPred=EXPLICIT x SAO are mutually exclusive (driver returns
    // UNSUPPORTED).  hevcehw_base_legacy_defaults.cpp:2724
    WithReason(MakeRule("hevc_sao", kHEVC, Action::Gray, "DISABLE",
                        IsNot("weighted_pred", "EXPLICIT")),
               "RuleReason_WPSAO"),

    // AVC VDEnc B-frames (probed at runtime): only break when LowPower is ON
    // *and* the GPU's VDEnc pipeline lacks B-frame support (probe, <DG2);
    // with low-power off the VME path is fine -- hence conflict semantics.
    WithConflict(WithReason(MakeRule("b_frames", kAVC, Action::Gray, nullptr,
                                     Is("low_power", "ON"),
                                     FeatNot("lp_b_frames")),
                            "RuleReason_LPBFrames")),
};

// Packed runtime layout; condOffset indexes kRuleTables.conds.
struct PackedCond {
  const char *opt;
  const char *str;   // StrEq/StrNe: value a; FieldGt: rhs option; else nullptr
  int32_t num;       // Int* / BoolIs operand, or StrIn/StrNotIn index into strVals
  uint8_t nvals;     // StrIn/StrNotIn: string count starting at num
  Op op;
};
static_assert(sizeof(PackedCond) == 24, "PackedCond layout grew");

struct Rule {
  const char *option;
  const char *neutral;
  const char *reason;
  uint16_t condOffset;
  uint8_t codecs;
  Action action;
  bool conflict;
  uint8_t nconds;
};
static_assert(sizeof(Rule) == 32, "Rule layout grew");

consteval size_t PackedCondCount() {
  size_t n = 0;
  for (const auto &S : kRuleSpecs)
    n += S.nconds;
  return n;
}

consteval size_t StrValCount() {
  size_t n = 0;
  for (const auto &S : kRuleSpecs) {
    for (uint8_t i = 0; i < S.nconds; ++i) {
      const Cond &C = S.conds[i];
      if (C.op == Op::StrIn || C.op == Op::StrNotIn)
        n += static_cast<size_t>(C.a != nullptr) +
             static_cast<size_t>(C.b != nullptr) +
             static_cast<size_t>(C.c != nullptr) +
             static_cast<size_t>(C.d != nullptr) +
             static_cast<size_t>(C.e != nullptr);
    }
  }
  return n;
}

struct RuleTables {
  std::array<Rule, std::size(kRuleSpecs)> rules;
  std::array<PackedCond, PackedCondCount()> conds;
  std::array<const char *, StrValCount()> strVals;
};

consteval RuleTables BuildRuleTables() {
  RuleTables T{};
  size_t ci = 0, si = 0;
  for (size_t r = 0; r < std::size(kRuleSpecs); ++r) {
    const RuleSpec &S = kRuleSpecs[r];
    T.rules[r] = Rule{.option = S.option,
                      .neutral = S.neutral,
                      .reason = S.reason,
                      .condOffset = static_cast<uint16_t>(ci),
                      .codecs = S.codecs,
                      .action = S.action,
                      .conflict = S.conflict,
                      .nconds = S.nconds};
    for (uint8_t i = 0; i < S.nconds; ++i) {
      const Cond &C = S.conds[i];
      PackedCond PC{.opt = C.opt,
                    .str = nullptr,
                    .num = C.num,
                    .nvals = 0,
                    .op = C.op};
      switch (C.op) {
      case Op::StrEq:
      case Op::StrNe:
        PC.str = C.a;
        break;
      case Op::FieldGt:
        PC.str = C.rhs;
        break;
      case Op::StrIn:
      case Op::StrNotIn: {
        const size_t start = si;
        const char *vals[5] = {C.a, C.b, C.c, C.d, C.e};
        for (const char *v : vals)
          if (v)
            T.strVals[si++] = v;
        PC.num = static_cast<int32_t>(start);
        PC.nvals = static_cast<uint8_t>(si - start);
        break;
      }
      default:
        break;
      }
      T.conds[ci++] = PC;
    }
  }
  return T;
}

inline constexpr RuleTables kRuleTables = BuildRuleTables();
static_assert(std::size(kRuleTables.conds) < 65535 &&
                  std::size(kRuleTables.strVals) < 65535,
              "Rule pool overflowed 16-bit index range");

inline constexpr const auto &kRules = kRuleTables.rules;

inline bool CondHolds(const PackedCond &C, obs_data_t *Settings,
                      bool (*FeatureFn)(const char *)) {
  switch (C.op) {
  case Op::StrEq:
    return std::string_view(obs_data_get_string(Settings, C.opt)) == C.str;
  case Op::StrNe:
    return std::string_view(obs_data_get_string(Settings, C.opt)) != C.str;
  case Op::StrIn: {
    const std::string_view v = obs_data_get_string(Settings, C.opt);
    for (uint8_t i = 0; i < C.nvals; ++i)
      if (const char *s = kRuleTables.strVals[C.num + i]; s && v == s)
        return true;
    return false;
  }
  case Op::StrNotIn: {
    const std::string_view v = obs_data_get_string(Settings, C.opt);
    for (uint8_t i = 0; i < C.nvals; ++i)
      if (const char *s = kRuleTables.strVals[C.num + i]; s && v == s)
        return false;
    return true;
  }
  case Op::IntEq:
    return obs_data_get_int(Settings, C.opt) == C.num;
  case Op::IntNe:
    return obs_data_get_int(Settings, C.opt) != C.num;
  case Op::IntGt:
    return obs_data_get_int(Settings, C.opt) > C.num;
  case Op::IntLt:
    return obs_data_get_int(Settings, C.opt) < C.num;
  case Op::FieldGt:
    return obs_data_get_int(Settings, C.opt) > obs_data_get_int(Settings, C.str);
  case Op::BoolIs:
    // obs bool items store true/false and obs_data_get_string returns "" for
    // them, so string comparisons can never match a checkbox
    return obs_data_get_bool(Settings, C.opt) == (C.num != 0);
  case Op::Feature:
    // without a resolver (parse-side sanitization) assume features exist;
    // the driver corrects anything we got wrong at Init time.
    return FeatureFn ? FeatureFn(C.opt) : true;
  case Op::FeatureNot:
    return FeatureFn ? !FeatureFn(C.opt) : false;
  case Op::Never:
    return false;
  }
  return true;
}

inline bool RuleUsable(const Rule &R, obs_data_t *Settings,
                       bool (*FeatureFn)(const char *)) {
  bool all = true;
  for (uint8_t i = 0; i < R.nconds; ++i) {
    if (!CondHolds(kRuleTables.conds[R.condOffset + i], Settings, FeatureFn)) {
      all = false;
      break;
    }
  }
  // conflict rows describe the BROKEN state: unusable exactly when all conds hold
  return R.conflict ? !all : all;
}

// UI side: Hide rows drive visibility, Gray rows drive enabled state (value untouched); reason-bearing Gray
// rows append reason to "?" tooltip. Returns a visual-state signature so caller can skip OBS properties rebuild.
// VisibleGray (optional) reports if any visible control is disabled: OBS frontend force-enables all widgets via
// SetDisabled(false) on every edit BEFORE modified callbacks run, so skipping rebuild is unsafe while gray exists.
inline std::string ApplyToProperties(obs_properties_t *Props,
                                     obs_data_t *Settings,
                                     enum codec_enum Codec,
                                     bool (*FeatureFn)(const char *),
                                     bool *VisibleGray = nullptr) {
  const uint8_t bit = CodecBit(Codec);
  std::string sig;
  sig.reserve(512);
  if (VisibleGray)
    *VisibleGray = false;

  // Collect all active reasons per option so multi-row conflicts keep every reason
  std::unordered_map<std::string_view, std::string> active;
  std::unordered_set<std::string_view> reason_options;
  for (const Rule &R : kRules) {
    if (R.action != Action::Gray || !R.reason)
      continue;
    if (R.codecs && !(R.codecs & bit))
      continue;
    auto *p = obs_properties_get(Props, R.option);
    if (!p)
      continue;
    reason_options.insert(R.option);
    if (RuleUsable(R, Settings, FeatureFn))
      continue;
    std::string &s = active[R.option];
    if (!s.empty())
      s += "\n";
    s += obs_module_text(R.reason);
  }

  // Multiple rows on one option AND together (all must judge usable); collect first so later rows
  // cannot overwrite earlier verdicts.
  std::unordered_map<std::string_view, bool> visible;
  std::unordered_map<std::string_view, bool> enabled;
  for (const Rule &R : kRules) {
    if (R.codecs && !(R.codecs & bit))
      continue;
    if (!obs_properties_get(Props, R.option))
      continue;
    const bool usable = RuleUsable(R, Settings, FeatureFn);
    auto [it, inserted] = (R.action == Action::Hide ? visible : enabled)
                              .try_emplace(R.option, true);
    it->second = it->second && usable;
  }

  for (const Rule &R : kRules) {
    if (R.codecs && !(R.codecs & bit))
      continue;
    auto *p = obs_properties_get(Props, R.option);
    if (!p)
      continue;
    const bool usable =
        R.action == Action::Hide ? visible[R.option] : enabled[R.option];
    sig += R.option;
    sig += R.action == Action::Hide ? 'v' : 'e';
    sig += usable ? '1' : '0';
    sig += ';';
    if (R.action == Action::Hide) {
      obs_property_set_visible(p, usable);
      if (!usable && R.neutral)
        obs_data_set_string(Settings, R.option, R.neutral);
    } else {
      obs_property_set_enabled(p, usable);
    }
  }

  // evaluated after the apply loop so Hide verdicts are already reflected in
  // obs_property_visible -- gray-on-hidden controls can't be wiped
  if (VisibleGray) {
    for (const auto &Entry : enabled) {
      if (Entry.second)
        continue;
      auto *p = obs_properties_get(Props, Entry.first.data());
      if (p && obs_property_visible(p)) {
        *VisibleGray = true;
        break;
      }
    }
  }

  // Strip all reason lines the table can add, then append active ones
  for (const auto option : reason_options) {
    // the views all come from string literals, data() is null-terminated
    auto *p = obs_properties_get(Props, option.data());
    if (!p)
      continue;
    const char *cur = obs_property_long_description(p);
    std::string base = cur ? cur : "";
    for (const Rule &R2 : kRules) {
      if (R2.action != Action::Gray || !R2.reason ||
          std::string_view(R2.option) != option)
        continue;
      if (R2.codecs && !(R2.codecs & bit))
        continue;
      const std::string suffix =
          std::string("\n\n") + obs_module_text(R2.reason);
      for (auto pos = base.rfind(suffix); pos != std::string::npos &&
           pos + suffix.size() == base.size();
           base.resize(pos), pos = base.rfind(suffix)) {
      }
    }
    if (auto it = active.find(option); it != active.end()) {
      base += "\n\n" + it->second;
      sig += option;
      sig += "=r;";
    } else {
      sig += option;
      sig += "=b;";
    }
    const char *curAfter = obs_property_long_description(p);
    // only touch the widget when the text actually changed -- rewriting the
    // same tooltip churns the properties view (and piles up orphaned bubbles)
    if (!curAfter || base != curAfter)
      obs_property_set_long_description(p, base.c_str());
  }
  return sig;
}

// Parse side: snap unusable options that specify `neutral` to that value before building mfx params.
// Options without `neutral` are left for the driver to correct at Init.
inline void SanitizeConflicts(obs_data_t *Settings, enum codec_enum Codec,
                              bool (*FeatureFn)(const char *)) {
  const uint8_t bit = CodecBit(Codec);
  for (const Rule &R : kRules) {
    if (!R.neutral)
      continue;
    if (R.codecs && !(R.codecs & bit))
      continue;
    if (RuleUsable(R, Settings, FeatureFn))
      continue;
    obs_data_set_string(Settings, R.option, R.neutral);
  }
}

} // namespace qsv_rules
