#pragma once
#include "chimera_engine.hpp"
#include "../plugin_shell/Presets.h"
#include <algorithm>
#include <array>

namespace chimerax::bench {
constexpr int kNumBenchInstruments = static_cast<int>(kFactoryPresets.size());

struct InstrumentSpec {
    int id;
    const char* shortName;
    bool isPlucked;              // decaying/struck excitation vs continuous sustain
    int refMidi;
    int minMidi;
    int maxMidi;
    int midiStep;                // chromatic step for T5 (1 = every semitone)
    const char* refSinglesDir;   // under reference_singles/
    const char* refAudioFile;    // under reference_audio/
    int refAudioMidi;
};

constexpr std::array<InstrumentSpec, kNumBenchInstruments> kSpecs = {{
    {  0, "Nylon Guitar",    true,  50, 40, 67, 1, "00_nylon_guitar", "01_guitar_D3.wav",       50 },
    {  1, "Steel Guitar",    true,  50, 40, 67, 1, "01_steel_guitar", nullptr,                  50 },
    {  2, "Concert Harp",    true,  62, 48, 79, 2, nullptr,           "16_harp_D4.wav",         62 },
    {  3, "Solo Violin",     false, 62, 55, 81, 1, "03_violin",       "03_violin_D4.wav",       62 },
    {  4, "Solo Cello",      false, 50, 36, 62, 1, "04_cello",        "02_cello_D3.wav",        50 },
    {  5, "Sul Ponticello",  false, 62, 55, 77, 1, nullptr,           nullptr,                  62 },
    {  6, "Solo Trumpet",    false, 62, 53, 79, 1, "06_trumpet",      "04_trumpet_D4.wav",      62 },
    {  7, "French Horn",     false, 50, 38, 74, 2, "07_horn",         "05_horn_D3.wav",         50 },
    {  8, "Trombone",        false, 50, 40, 67, 1, "08_trombone",     "06_trombone_D3.wav",     50 },
    {  9, "Warm Clarinet",   false, 50, 50, 77, 1, "09_clarinet",     "07_clarinet_D3.wav",     50 },
    { 10, "Tenor Sax",       false, 50, 44, 78, 2, "10_sax",          "08_tenor_sax_D3.wav",    50 },
    { 11, "Concert Flute",   false, 62, 60, 86, 1, "11_flute",        "09_flute_D4.wav",        62 },
    { 12, "Shakuhachi",      false, 62, 62, 86, 2, nullptr,           nullptr,                  62 },
    { 13, "Concert Marimba", true,  62, 48, 84, 2, nullptr,           "10_marimba_D4.wav",      62 },
    { 14, "Glockenspiel",    true,  81, 76, 96, 2, nullptr,           "11_glockenspiel_A5.wav", 81 },
    { 15, "Taiko & Timpani", true,  38, 36, 48, 1, nullptr,           "12_timpani_D2.wav",      38 },
    { 16, "Hand Drum/Conga", true,  43, 38, 52, 1, nullptr,           nullptr,                  43 },
    { 17, "Tibetan Gong",    true,  45, 36, 60, 2, nullptr,           "13_gong_hit.wav",        45 },
    { 18, "Vintage Tine",    true,  60, 40, 76, 2, nullptr,           nullptr,                  60 },
    { 19, "Bowed Bowl",      false, 69, 60, 84, 2, nullptr,           "15_nepalese_bell.wav",   69 },
    { 20, "Choir Vocal",     false, 60, 48, 79, 2, nullptr,           nullptr,                  60 },
    { 21, "Handpan",         true,  62, 50, 74, 2, nullptr,           nullptr,                  62 },
    { 22, "Ocarina",         false, 74, 72, 91, 1, nullptr,           "14_ocarina_D5.wav",      74 },
    { 23, "Sitar Jawari",    true,  50, 48, 67, 1, nullptr,           nullptr,                  50 },
    { 24, "Orchestral Tuba", false, 38, 29, 53, 2, nullptr,           nullptr,                  38 },
    { 25, "Concert Grand",    true, 60, 21,108, 1, nullptr,           nullptr,                  60 },
}};

// ============================================================================
// Preset -> EngineParams Mapping (matches plugin & tools/render_all_presets.cpp)
// ============================================================================
inline chimerax::dsp::EngineParams makeEngineParams(
    const chimerax::Preset& pr,
    int osFactor,
    bool dryMode,
    bool disableVibrato,
    double humanizeAmt) noexcept
{
    chimerax::dsp::EngineParams p;
    p.exciterX           = pr.exX;
    p.exciterY           = pr.exY;
    p.exciterForce       = pr.force;
    p.exciterTone        = pr.tone;
    p.resonatorX         = pr.resX;
    p.resonatorY         = pr.resY;
    p.resonatorStiffness = pr.stiffness;
    p.resonatorDamping   = pr.damping;
    p.couplingBridge     = pr.coupling;
    p.spaceMode          = false;
    p.cavitySize         = pr.cavitySize;
    p.cavityWidth        = pr.cavityW;
    p.cavityHeight       = pr.cavityH;
    p.cavityDepth        = pr.cavityD;
    p.wallMaterial       = pr.wallMaterial;
    p.cavityFeedback     = pr.feedback;
    p.stereoWidth        = pr.stereo;
    p.micX               = pr.micX;
    p.micY               = pr.micY;
    p.outputGainDb       = pr.outputDb;
    p.oversamplingFactor = osFactor;

    p.bodyIrId           = dryMode ? 0 : pr.ex.bodyIrId;
    p.bodyIrMix          = dryMode ? 0.0f : pr.ex.bodyIrMix;
    p.vibDelayMs         = (dryMode || disableVibrato) ? 0.0f : pr.ex.vibDelayMs;
    p.exprSwell          = pr.ex.exprSwell;
    p.bowHairWidth       = pr.ex.bowHairWidth;
    p.bowScratch         = pr.ex.bowScratch;

    for (size_t i = 0; i < 4; ++i) {
        p.mods[i].dest   = pr.mods[i].dest;
        p.mods[i].amount = pr.mods[i].amt;
        p.mods[i].paramA = pr.mods[i].paramA;
        p.mods[i].paramB = pr.mods[i].paramB;
    }

    const auto& ex = pr.ex;
    auto& ep = p.expert;
    ep.humanize         = humanizeAmt;
    ep.pickSnapScale    = ex.pickSnap;
    ep.pluckPos         = ex.pluckPos;
    ep.pluckCombDepth   = ex.pluckComb;
    ep.pickDir          = ex.pickDir;
    ep.commutedBodyMix  = ex.commutedMix;
    ep.strPolDetuneCt   = ex.strPolDetune;
    ep.strPolCoupling   = ex.strPolCoup;
    ep.strPolDampRatio  = ex.strPolDamp;

    ep.bowPosBeta       = ex.bowPosBeta;
    ep.bowSlope         = ex.bowSlope;
    ep.bowOffset        = ex.bowOffset;
    ep.bowRosinScale    = ex.bowRosin;
    ep.bowHpfRatio      = ex.bowHpfRatio;
    ep.bowVelFeedback   = ex.bowVelFb;

    ep.reedBoreType     = ex.reedBoreType;
    ep.reedStiffness    = ex.reedStiff;
    ep.reedAperture     = ex.reedApert;
    ep.reedNoise        = ex.reedNoise;
    ep.grainRateScale   = ex.reedBite;

    ep.resonatorFamily  = ex.resFamily;
    ep.fluteJetRatio    = ex.fluteJetRatio;
    ep.fluteJetNoise    = ex.fluteJetNoise;
    ep.fluteJetFb       = ex.fluteJetFb;
    ep.fluteEndRefl     = ex.fluteEndRefl;
    ep.brassLipTension  = ex.brassLipTension;
    ep.brassBellFlare   = ex.brassBellFlare;
    ep.brassShock       = ex.brassShock;
    ep.boreTonehole     = ex.boreTonehole;
    ep.vocalVowel       = ex.vocalVowel;
    ep.shellShape       = ex.shellShape;
    ep.vesselPort       = ex.vesselPort;
    ep.springDisp       = ex.springDisp;

    ep.vibRateHz        = ex.vibRateHz;
    ep.vibDepthCents    = (dryMode || disableVibrato) ? 0.0 : static_cast<double>(ex.vibDepthCents);
    ep.exEnvAttackMs    = ex.exEnvAttMs;
    ep.exEnvDecayMs     = ex.exEnvDecMs;
    ep.exEnvSustain     = ex.exEnvSus;
    ep.exEnvReleaseMs   = ex.exEnvRelMs;
    ep.exHpfHz          = ex.exHpfHz;
    ep.exEqMidHz        = ex.exEqMidHz;
    ep.exEqMidDb        = ex.exEqMidDb;

    ep.modalDecaySlope  = ex.modalSlope;
    ep.pickupPosL       = ex.pickPosL;
    ep.pickupPosR       = ex.pickPosR;
    ep.bridgeHpfHz      = ex.bridgeHpfHz;
    ep.pickupDriveScale = ex.pickupDrive;
    ep.membraneDropSt   = ex.membDropSt;
    ep.membDropDecayMs  = ex.membDecayMs;
    ep.modalSpread      = ex.modalSpread;
    ep.barMetalMix      = ex.barMetalMix;
    ep.plateShimmerAmt  = ex.plateShimmer;
    ep.plateDispStages  = std::clamp(ex.plateDispStages + 1, 1, 4);
    ep.resEqMidHz       = ex.resEqMidHz;
    ep.resEqMidDb       = ex.resEqMidDb;

    ep.releaseScale     = ex.releaseScale;
    ep.pitchEnvStartSt  = ex.pitchEnvStartSt;
    ep.pitchEnvDecayMs  = ex.pitchEnvDecayMs;
    ep.pitchEnvCurve    = ex.pitchEnvCurve;
    ep.pitchEnvRelSt    = ex.pitchEnvRelSt;
    ep.pitchEnvVel      = ex.pitchEnvVel;
    ep.glideTimeMs      = ex.glideMs;
    ep.bodyModeQScale   = ex.bodyModeQ;
    ep.bodyModeGain     = ex.bodyModeGain;
    ep.directHpfHz      = ex.directHpfHz;
    ep.directMicMix     = ex.directMicMix;
    ep.erMix            = ex.erMix;
    ep.eqScoopHz        = ex.eqScoopHz;
    ep.eqScoopDepth     = ex.eqScoopDb;
    ep.eqAirBoost       = ex.eqAirBoost;
    ep.ceilingThresh    = chimerax::dsp::dbToLinear(ex.ceilThreshDb);
    ep.enableCeiling    = !dryMode;
    ep.fluteEmbAngle           = ex.fluteEmbAngle;
    ep.fluteMuraiki            = ex.fluteMuraiki;
    ep.magneticPickupMode      = ex.magneticPickupMode;
    ep.barGeometryMode         = ex.barGeometryMode;
    ep.membraneArticulation    = ex.membraneArticulation;
    ep.membraneCongaMix        = ex.membraneCongaMix;
    ep.naturalRingOutOnRelease = ex.naturalRingOutOnRelease;

    if (dryMode) {
        p.masterFx = chimerax::dsp::MasterFxParams{};
    } else {
        p.masterFx.chorusOn    = pr.fx.chorusOn;
        p.masterFx.chorusRate  = pr.fx.chorusRate;
        p.masterFx.chorusDepth = pr.fx.chorusDepth;
        p.masterFx.chorusMix   = pr.fx.chorusMix;
        p.masterFx.reverbOn    = pr.fx.reverbOn;
        p.masterFx.reverbType  = pr.fx.reverbType;
        p.masterFx.reverbSize  = pr.fx.reverbSize;
        p.masterFx.reverbDamp  = pr.fx.reverbDamp;
        p.masterFx.reverbMix   = pr.fx.reverbMix;
    }
    return p;
}

} // namespace chimerax::bench
