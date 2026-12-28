#pragma once
#include <array>

namespace chimerax {

struct PresetMod {
    int dest = 0;     // 0=Off, 1=ExX, 2=ExY, 3=Force, 4=Tone, 5=ResX, 6=ResY, 7=Stiff, 8=Damp, 9=Coupling, 10=CavitySize, 11=WallMat, 12=MicX, 13=MicY
    float amt = 0.0f; // -1.0 .. +1.0
    float paramA = 0.25f;
    float paramB = 0.0f;
};

// Complete per-preset PASP physical modeling, ENV/EQ & 3D Body parameters
struct PresetExpert {
    // Pluck & Dual-Pol EKS String (universal musical morph defaults!)
    float pickSnap      = 0.55f;
    float pluckPos      = 0.21f;
    float pluckComb     = 0.72f;
    float pickDir       = 0.0f;
    float commutedMix   = 0.45f;
    float strPolDetune  = 1.5f;
    float strPolCoup    = 0.12f;
    float strPolDamp    = 0.66f;

    // PASP Bowed String (Friedlander Stick-Slip)
    float bowPosBeta    = 0.128f;
    float bowSlope      = 4.6f;
    float bowOffset     = 0.0f;
    float bowRosin      = 0.82f;
    float bowHpfRatio   = 0.95f;
    float bowVelFb      = 0.18f;

    // PASP Single-Reed Bore (Clarinet / Sax / Oboe)
    int reedBoreType    = 0;      // 0=Cylindrical Clarinet, 1=Conical Sax/Oboe
    float reedStiff     = -0.44f;
    float reedApert     = 0.72f;
    float reedNoise     = 0.08f;
    float reedBite      = 1.0f;

    // PASP Air-Jet Flute, Dedicated Air Bore / Brass Horn & Vocal/Shell/Spring Physics
    int resFamily         = 0;      // 0=SOLID, 1=AIR BORE, 2=VOCAL & SHELL, 3=PIANO
    float fluteJetRatio   = 0.48f;
    float fluteJetNoise   = 0.14f;
    float fluteJetFb      = 0.52f;
    float fluteEndRefl    = 0.56f;
    float brassLipTension = 1.02f;
    float brassBellFlare  = 0.55f;
    float brassShock      = 0.45f;
    float boreTonehole    = 0.35f;
    float vocalVowel      = 0.0f;
    float shellShape      = 0.50f;
    float vesselPort      = 0.45f;
    float springDisp      = 0.45f;

    // Shared Exciter ADSR, Vibrato & Exciter EQ
    float vibRateHz     = 5.4f;
    float vibDepthCents = 0.0f;
    float exEnvAttMs    = 140.0f;
    float exEnvDecMs    = 6.0f;
    float exEnvSus      = 1.0f;
    float exEnvRelMs    = 95.0f;
    float exHpfHz       = 20.0f;
    float exEqMidHz     = 1200.0f;
    float exEqMidDb     = 0.0f;

    // Resonator, Banded Metal, Plate & Membrane
    float modalSlope    = 1.0f;
    float pickPosL      = 0.19f;
    float pickPosR      = 0.29f;
    float bridgeHpfHz   = 150.0f;
    float pickupDrive   = 0.0f;
    float membDropSt    = 2.11f;
    float membDecayMs   = 36.0f;
    float modalSpread   = 0.24f;
    float barMetalMix   = -0.05f; // <0 = auto from stiffness
    float plateShimmer  = 1.0f;
    int plateDispStages = 3;      // choice index 0..3 -> 1..4 stages
    float resEqMidHz    = 1400.0f;
    float resEqMidDb    = 0.0f;

    // Voice, Pitch Curve, Portamento, 3D Body, Direct/ER Mix & Clarity EQ
    float releaseScale    = 1.0f;
    float pitchEnvStartSt = 0.0f;
    float pitchEnvDecayMs = 35.0f;
    float pitchEnvCurve   = -0.45f;
    float pitchEnvRelSt   = 0.0f;
    float pitchEnvVel     = 0.50f;
    float glideMs         = 0.0f;
    float bodyModeQ       = 1.0f;
    float bodyModeGain  = 1.0f;
    float directHpfHz   = 72.0f;
    float directMicMix  = 1.0f;
    float erMix         = 0.55f;
    float eqScoopHz     = 280.0f;
    float eqScoopDb     = 0.32f;
    float eqAirBoost    = 0.24f;
    float ceilThreshDb  = -1.5f;

    // 512-Tap Stereo Acoustic Body IR Convolver
    int bodyIrId        = 0;      // 0=Off, 1..10 = Acoustic Body IRs (see body_irs.hpp)
    float bodyIrMix     = 0.0f;   // 0.0..1.0 wet/dry Body IR blend

    // Phase 2: Expressive Sustain, Delayed Human Vibrato & Bow Hair/Scratch Physics
    float vibDelayMs    = 0.0f;   // 0..500 ms delayed vibrato onset
    float exprSwell     = 0.0f;   // 0..1 living messa-di-voce sustain swell
    float bowHairWidth  = 0.0f;   // 0..1 finite bow-hair width contact smoothing
    float bowScratch    = 0.0f;   // 0..1 pre-Helmholtz rosin bite transient

    // Phase 2A/2B: Explicit Physical Component Decoupling & Shakuhachi Embouchure
    float fluteEmbAngle          = 0.0f;  // -1..+1 meri/kari embouchure angle
    float fluteMuraiki           = 0.0f;  // 0..1 explosive shakuhachi muraiki breath attack
    int magneticPickupMode       = -1;    // -1=Auto, 0=Off, 1=On (Rhodes only)
    int barGeometryMode          = -1;    // -1=Auto, 0=FreeFreeWood/Marimba, 1=FreeFreeMetal/Glock, 2=Cantilever/Rhodes
    int membraneArticulation     = -1;    // -1=Auto, 0=Bass, 1=Open, 2=Muted, 3=Slap
    float membraneCongaMix       = -1.0f; // <0=Auto, 0=Timpani, 1=Conga
    bool naturalRingOutOnRelease = false; // true: Harp/Gong/Bowl/Handpan/Sitar ring out naturally unless CC67 damper
};

struct PresetFx {
    bool chorusOn    = false;
    float chorusRate = 0.60f;
    float chorusDepth = 0.50f;
    float chorusMix  = 0.30f;

    bool reverbOn    = false;
    int reverbType   = 0; // 0 = ROOM, 1 = PLATE
    float reverbSize = 0.50f;
    float reverbDamp = 0.50f;
    float reverbMix  = 0.18f;
};

struct Preset {
    const char* name;
    const char* category;  // STRINGS | BOWED | WINDS | PERCUSSION | HYBRID
    const char* engineTag; // Short physical architecture badge
    const char* desc;      // Concise acoustic description for Preset Browser
    float exX, exY, force, tone;
    float resX, resY, stiffness, damping;
    float coupling;
    bool spaceMode; // Always false (pure 3D Acoustic BODY engine)
    float cavitySize, cavityW, cavityH, cavityD;
    float wallMaterial, feedback, stereo;
    float micX, micY, outputDb;
    std::array<PresetMod, 4> mods;
    PresetExpert ex{};
    PresetFx fx{};
};

inline constexpr std::array<Preset, 26> kFactoryPresets = {{
    // 0: Nylon Acoustic Guitar
    { "Nylon Acoustic Guitar", "STRINGS", "2-POL EKS GUITAR",
      "Warm classical nylon string with organic finger pluck & commuted spruce body",
      0.00f, 0.00f, 0.54f, 0.44f,
      0.00f, 0.00f, 0.010f, 0.165f,
      0.22f, false,
      0.44f, 0.56f, 0.68f, 0.40f,
      0.08f, 0.18f, 0.54f,
      0.36f, 0.80f, -2.5f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.05f, 0.01f, 0.16f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .pickSnap = 0.58f, .pluckPos = 0.24f, .pluckComb = 0.50f, .pickDir = 0.34f, .commutedMix = 0.72f,
        .strPolDetune = 1.4f, .strPolCoup = 0.13f, .strPolDamp = 0.74f, .exEnvAttMs = 2.2f, .exEnvDecMs = 14.0f,
        .exEnvSus = 0.82f, .exEnvRelMs = 120.0f, .exHpfHz = 45.0f, .exEqMidHz = 2500.0f, .exEqMidDb = -1.8f,
        .modalSlope = 0.90f, .pickPosL = 0.24f, .pickPosR = 0.29f, .bridgeHpfHz = 62.0f, .pickupDrive = 0.0f,
        .resEqMidHz = 2200.0f, .resEqMidDb = -1.8f, .releaseScale = 1.55f, .pitchEnvStartSt = 0.08f, .pitchEnvDecayMs = 24.0f,
        .pitchEnvCurve = -0.65f, .pitchEnvVel = 0.50f, .bodyModeQ = 1.05f, .bodyModeGain = 1.30f, .directHpfHz = 62.0f,
        .directMicMix = 0.86f, .erMix = 0.38f, .eqScoopHz = 280.0f, .eqScoopDb = 0.16f, .eqAirBoost = 0.14f,
        .bodyIrId = 1, .bodyIrMix = 0.80f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.45f, .reverbDamp = 0.58f, .reverbMix = 0.15f } },
    // 1: Steel Acoustic Guitar
    { "Steel Acoustic Guitar", "STRINGS", "2-POL EKS GUITAR",
      "Warm bronze-string dreadnought with smooth pick attack & natural woody ring",
      0.00f, 0.00f, 0.56f, 0.666f,
      0.00f, 0.00f, 0.020f, 0.115f,
      0.22f, false,
      0.48f, 0.58f, 0.72f, 0.42f,
      0.06f, 0.18f, 0.58f,
      0.35f, 0.82f, -3.0f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.06f, 0.01f, 0.14f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .pickSnap = 0.78f, .pluckPos = 0.206f, .pluckComb = 0.60f, .pickDir = 0.13f, .commutedMix = 0.76f,
        .strPolDetune = 1.32f, .strPolCoup = 0.14f, .strPolDamp = 0.66f, .exEnvAttMs = 1.5f, .exEnvDecMs = 11.0f,
        .exEnvSus = 0.85f, .exEnvRelMs = 110.0f, .exHpfHz = 48.0f, .exEqMidHz = 2500.0f, .exEqMidDb = -2.0f,
        .modalSlope = 0.98f, .pickPosL = 0.22f, .pickPosR = 0.25f, .bridgeHpfHz = 62.0f, .pickupDrive = 0.0f,
        .resEqMidHz = 340.0f, .resEqMidDb = 1.0f, .releaseScale = 1.67f, .pitchEnvStartSt = 0.09f, .pitchEnvDecayMs = 45.0f,
        .pitchEnvCurve = -0.70f, .pitchEnvVel = 0.55f, .bodyModeQ = 1.08f, .bodyModeGain = 1.55f, .directHpfHz = 62.0f,
        .directMicMix = 0.77f, .erMix = 0.44f, .eqScoopHz = 290.0f, .eqScoopDb = 0.04f, .eqAirBoost = 0.12f,
        .bodyIrId = 2, .bodyIrMix = 0.33f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.48f, .reverbDamp = 0.44f, .reverbMix = 0.20f } },

    // 2: Concert Harp
    { "Concert Harp", "STRINGS", "2-POL EKS HARP",
      "Luminous open-plucked concert harp with long sympathetic wooden tail",
      0.00f, 0.00f, 0.76f, 0.48f,
      0.00f, 0.00f, 0.10f, 0.14f,
      0.48f, false,
      0.62f, 0.48f, 0.86f, 0.24f,
      0.08f, 0.52f, 0.68f,
      0.46f, 0.86f, -3.0f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.08f, 0.02f, 0.22f }, { 9, 0.10f, 0.50f, 0.45f } }},
      { .pickSnap = 0.68f, .pluckPos = 0.36f, .pluckComb = 0.56f, .pickDir = 0.45f, .commutedMix = 0.62f,
        .strPolDetune = 1.25f, .strPolCoup = 0.22f, .strPolDamp = 0.55f, .exEnvAttMs = 4.0f, .exEnvDecMs = 42.0f,
        .exEnvSus = 0.80f, .exEnvRelMs = 280.0f, .exHpfHz = 28.0f, .exEqMidHz = 2800.0f, .exEqMidDb = 0.0f,
        .modalSlope = 1.15f, .pickPosL = 0.24f, .pickPosR = 0.30f, .bridgeHpfHz = 65.0f, .pickupDrive = 0.0f,
        .resEqMidHz = 2400.0f, .resEqMidDb = 0.0f, .releaseScale = 1.85f, .pitchEnvStartSt = 0.12f, .pitchEnvDecayMs = 30.0f,
        .pitchEnvCurve = -0.60f, .pitchEnvVel = 0.55f, .bodyModeQ = 1.20f, .bodyModeGain = 1.15f, .directHpfHz = 60.0f,
        .directMicMix = 0.82f, .erMix = 0.32f, .eqScoopHz = 420.0f, .eqScoopDb = 0.12f, .eqAirBoost = 0.22f,
        .magneticPickupMode = 0, .naturalRingOutOnRelease = true },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.68f, .reverbDamp = 0.42f, .reverbMix = 0.26f } },
    // 3: Solo Violin (True Oscillator-Free PASP Split-String Bow + 8-Band Stradivarius Corpus + Violin Body IR!)
    { "Solo Violin", "BOWED", "PASP SPLIT BOW",
      "Self-oscillating Friedlander stick-slip bowed violin with Stradivarius wooden corpus",
      1.00f, 0.00f, 0.4800f, 0.7200f,
      0.00f, 0.00f, 0.2800f, 0.1800f,
      0.2400f, false,
      0.3400f, 0.4200f, 0.5400f, 0.3600f,
      0.1600f, 0.2400f, 0.46f,
      0.4200f, 0.7800f, -8.0f,
      {{ { 12, 0.08f, 0.20f, 2.0f }, { 4, 0.05f, 0.14f, 0.0f },
         { 0, 0.00f, 0.24f, 0.60f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .bowPosBeta = 0.1180f, .bowSlope = 4.6000f, .bowOffset = 0.0000f, .bowRosin = 1.2400f, .bowHpfRatio = 0.9200f,
        .bowVelFb = 0.2600f, .vibRateHz = 5.500f, .vibDepthCents = 27.0000f, .exEnvAttMs = 18.000f, .exEnvDecMs = 420.000f,
        .exEnvSus = 0.8800f, .exEnvRelMs = 240.000f, .exEqMidHz = 1400.00f, .exEqMidDb = 0.0000f, .modalSlope = 1.4000f,
        .pickPosL = 0.190f, .pickPosR = 0.240f, .bridgeHpfHz = 175.000f, .pickupDrive = 0.0000f, .resEqMidHz = 2450.00f,
        .resEqMidDb = -0.3000f, .releaseScale = 0.6600f, .pitchEnvStartSt = 0.0f, .pitchEnvDecayMs = 65.0f, .pitchEnvCurve = 0.15f,
        .pitchEnvVel = 0.35f, .glideMs = 0.0f, .bodyModeQ = 0.7800f, .bodyModeGain = 1.2500f, .directHpfHz = 160.000f,
        .directMicMix = 0.7800f, .erMix = 0.2600f, .eqScoopHz = 640.000f, .eqScoopDb = 0.1200f, .eqAirBoost = 0.1800f,
        .bodyIrId = 3, .bodyIrMix = 0.52f,
        .vibDelayMs = 110.0f, .exprSwell = 0.32f, .bowHairWidth = 0.52f, .bowScratch = 0.55f,
        .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.48f, .reverbDamp = 0.31f, .reverbMix = 0.54f } },
    // 4: Solo Cello (True Oscillator-Free PASP Split-String Bow + 8-Band Luthier Cello Corpus + Cello Body IR!)
    { "Solo Cello", "BOWED", "PASP SPLIT BOW",
      "Deep woody self-oscillating bowed cello with warm A0/B1 chest & singing bridge hill",
      1.00f, 0.00f, 0.5400f, 0.6000f,
      0.00f, 0.00f, 0.2600f, 0.2400f,
      0.2200f, false,
      0.5400f, 0.6200f, 0.8600f, 0.4200f,
      0.1800f, 0.2200f, 0.48f,
      0.4600f, 0.7600f, 0.0f,
      {{ { 12, 0.10f, 0.16f, 2.0f }, { 4, 0.05f, 0.13f, 0.0f },
         { 0, 0.00f, 0.32f, 0.65f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .bowPosBeta = 0.1150f, .bowSlope = 4.8000f, .bowOffset = 0.0000f, .bowRosin = 0.9600f, .bowHpfRatio = 0.9000f,
        .bowVelFb = 0.2800f, .vibRateHz = 5.650f, .vibDepthCents = 23.0f, .exEnvAttMs = 22.000f, .exEnvDecMs = 460.000f,
        .exEnvSus = 0.9000f, .exEnvRelMs = 175.000f, .exEqMidHz = 950.000f, .exEqMidDb = 0.0000f, .modalSlope = 1.3500f,
        .pickPosL = 0.180f, .pickPosR = 0.230f, .bridgeHpfHz = 62.000f, .pickupDrive = 0.0000f, .resEqMidHz = 1280.00f,
        .resEqMidDb = 0.4f, .releaseScale = 1.55f, .pitchEnvStartSt = 0.0f, .pitchEnvDecayMs = 85.0f, .pitchEnvCurve = 0.2f,
        .pitchEnvVel = 0.35f, .glideMs = 0.0f, .bodyModeQ = 1.0500f, .bodyModeGain = 1.2200f, .directHpfHz = 54.000f,
        .directMicMix = 0.654f, .erMix = 0.414f, .eqScoopHz = 360.000f, .eqScoopDb = 0.1000f, .eqAirBoost = 0.190f,
        .bodyIrId = 4, .bodyIrMix = 0.57f,
        .vibDelayMs = 170.0f, .exprSwell = 0.58f, .bowHairWidth = 0.31f, .bowScratch = 0.40f,
        .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.73f, .reverbDamp = 0.23f, .reverbMix = 0.641f } },
    // 5: Sul Ponticello Strings (Glassy Near-Bridge Bow with Intact Fundamental + Wooden Violin Corpus!)
    { "Sul Ponticello Strings", "BOWED", "PASP BOW (β=0.08)",
      "Glassy near-bridge sul ponticello bow with shimmering upper harmonics & warm wooden core",
      1.00f, 0.00f, 0.50f, 0.68f,
      0.00f, 0.00f, 0.12f, 0.24f,
      0.32f, false,
      0.52f, 0.58f, 0.64f, 0.56f,
      0.24f, 0.32f, 0.76f,
      0.32f, 0.68f, -7.5f,
      {{ { 12, 0.22f, 0.22f, 0.0f }, { 4, 0.06f, 0.16f, 2.0f },
         { 0, 0.00f, 0.30f, 0.65f }, { 9, 0.14f, 0.55f, 0.45f } }},
      { .bowPosBeta = 0.082f, .bowSlope = 4.6f, .bowRosin = 1.05f, .bowHpfRatio = 0.90f,
        .vibRateHz = 5.2f, .vibDepthCents = 7.5f,
        .exEnvAttMs = 55.0f, .exEnvDecMs = 280.0f, .exEnvSus = 0.90f, .exEnvRelMs = 240.0f,
        .bridgeHpfHz = 165.0f, .pickupDrive = 0.0f, .resEqMidHz = 2900.0f, .resEqMidDb = -0.5f,
        .releaseScale = 1.05f, .bodyModeQ = 1.00f, .bodyModeGain = 1.15f, .directHpfHz = 140.0f,
        .directMicMix = 0.72f, .erMix = 0.32f, .eqAirBoost = 0.14f,
        .bodyIrId = 3, .bodyIrMix = 0.65f,
        .vibDelayMs = 200.0f, .exprSwell = 0.65f, .bowHairWidth = 0.38f, .bowScratch = 0.40f,
        .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.74f, .reverbDamp = 0.42f, .reverbMix = 0.28f } },

    // 6: Solo Trumpet (True PASP Lip-Reed + Shock-Wave Bore + Flared Brass Bell!)
    { "Solo Trumpet", "BRASS", "PASP BRASS HORN",
      "Overlap notes to slur. Use CC11 for expression, CC2 for breath and CC1 for vibrato.",
      1.00f, 1.00f, 0.64f, 0.52f,
      1.00f, 1.00f, 0.0200f, 0.3500f,
      0.18f, false,
      0.56f, 0.42f, 0.86f, 0.54f,
      0.52f, 0.36f, 0.48f,
      0.72f, 0.84f, -3.5f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 4, 0.06f, 0.18f, 2.0f },
         { 0, 0.00f, 0.18f, 0.50f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .reedNoise = 0.14f, .resFamily = 1, .brassLipTension = 1.00f, .brassBellFlare = 0.48f, .brassShock = 0.50f,
        .boreTonehole = 0.08f, .vibRateHz = 5.13f, .vibDepthCents = 12.0f, .exEnvAttMs = 14.0f, .exEnvDecMs = 260.0f,
        .exEnvSus = 0.86f, .exEnvRelMs = 80.0f, .exEqMidHz = 2400.0f, .exEqMidDb = 0.0f, .modalSlope = 1.45f,
        .bridgeHpfHz = 65.0f, .pickupDrive = 0.0f, .resEqMidHz = 1200.0f, .resEqMidDb = 0.0f, .releaseScale = 0.78f,
        .pitchEnvStartSt = 0.0f, .pitchEnvDecayMs = 22.0f, .pitchEnvCurve = 0.1f, .pitchEnvVel = 0.45f, .bodyModeQ = 1.05f,
        .bodyModeGain = 0.95f, .directHpfHz = 140.0f, .directMicMix = 0.84f, .erMix = 0.42f, .eqScoopHz = 330.0f,
        .eqScoopDb = 0.20f, .eqAirBoost = 0.16f,
        .bodyIrId = 5, .bodyIrMix = 0.32f,
        .vibDelayMs = 190.0f, .exprSwell = 0.68f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.58f, .reverbDamp = 0.44f, .reverbMix = 0.24f } },
    // 7: French Horn (Conical-to-Flared Warm Orchestral Brass Horn!)
    { "French Horn", "BRASS", "PASP CONE HORN",
      "F/Bb double horn. Overlap to slur, lift for a new attack. CC11 expression, CC2 breath, CC1 vibrato.",
      1.00f, 1.00f, 0.58f, 0.36f,
      1.00f, 1.00f, 0.08f, 0.40f,
      0.34f, false,
      0.66f, 0.42f, 0.64f, 0.58f,
      0.14f, 0.36f, 0.62f,
      0.60f, 0.68f, -3.0f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 4, 0.05f, 0.14f, 2.0f },
         { 0, 0.00f, 0.18f, 0.50f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .reedNoise = 0.16f, .resFamily = 1, .brassLipTension = 0.98f, .brassBellFlare = 0.22f, .brassShock = 0.48f,
        .boreTonehole = 0.24f, .vibRateHz = 4.85f, .vibDepthCents = 6.5f, .exEnvAttMs = 28.0f, .exEnvDecMs = 360.0f,
        .exEnvSus = 0.88f, .exEnvRelMs = 180.0f, .exEqMidHz = 900.0f, .exEqMidDb = 0.0f, .modalSlope = 0.95f,
        .bridgeHpfHz = 68.0f, .pickupDrive = 0.0f, .resEqMidHz = 650.0f, .resEqMidDb = 0.0f, .releaseScale = 1.05f,
        .pitchEnvStartSt = 0.0f, .pitchEnvDecayMs = 26.0f, .pitchEnvCurve = 0.2f, .glideMs = 0.0f, .bodyModeQ = 1.20f,
        .bodyModeGain = 1.20f, .directHpfHz = 75.0f, .directMicMix = 0.78f, .erMix = 0.36f, .eqScoopHz = 260.0f,
        .eqScoopDb = 0.18f, .eqAirBoost = 0.12f,
        .bodyIrId = 6, .bodyIrMix = 0.55f,
        .vibDelayMs = 220.0f, .exprSwell = 0.60f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.72f, .reverbDamp = 0.46f, .reverbMix = 0.28f } },
    // 8: Orchestral Trombone (Deep Slide Brass Horn + Portamento Glide!)
    { "Orchestral Trombone", "BRASS", "PASP SLIDE HORN",
      "Overlap to move the slide. Repeat a pitch for a soft tongue. CC11 expression, CC2 breath, CC1 vibrato.",
      1.00f, 1.00f, 0.66f, 0.40f,
      1.00f, 1.00f, 0.05f, 0.26f,
      0.26f, false,
      0.52f, 0.56f, 0.54f, 0.34f,
      0.42f, 0.30f, 0.56f,
      0.62f, 0.66f, -3.0f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 4, 0.06f, 0.15f, 2.0f },
         { 0, 0.00f, 0.18f, 0.50f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .reedNoise = 0.18f, .resFamily = 1, .brassLipTension = 1.00f, .brassBellFlare = 0.36f, .brassShock = 0.55f,
        .boreTonehole = 0.02f, .vibRateHz = 4.51f, .vibDepthCents = 8.6f, .exEnvAttMs = 23.0f, .exEnvDecMs = 420.0f,
        .exEnvSus = 0.86f, .exEnvRelMs = 180.0f, .exEqMidHz = 1400.0f, .exEqMidDb = 0.0f, .modalSlope = 0.95f,
        .bridgeHpfHz = 55.0f, .pickupDrive = 0.0f, .resEqMidHz = 1200.0f, .resEqMidDb = 0.0f, .releaseScale = 0.92f,
        .pitchEnvStartSt = 0.0f, .pitchEnvDecayMs = 30.0f, .pitchEnvCurve = 0.15f, .glideMs = 0.0f, .bodyModeQ = 1.00f,
        .bodyModeGain = 1.20f, .directHpfHz = 62.0f, .directMicMix = 0.78f, .erMix = 0.40f, .eqScoopHz = 240.0f,
        .eqScoopDb = 0.18f, .eqAirBoost = 0.25f,
        .bodyIrId = 7, .bodyIrMix = 0.50f,
        .vibDelayMs = 200.0f, .exprSwell = 0.55f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.64f, .reverbDamp = 0.48f, .reverbMix = 0.25f } },
    // 9: Warm Clarinet (True PASP Cylindrical Half-Wave Reed Bore!)
    { "Warm Clarinet", "WINDS", "PASP CYL BORE",
      "Self-oscillating single-reed cylindrical bore with hollow odd harmonics & toneholes",
      1.00f, 1.00f, 0.48f, 0.36f,
      0.00f, 0.00f, 0.24f, 0.34f,
      0.30f, false,
      0.34f, 0.36f, 0.56f, 0.64f,
      0.26f, 0.42f, 0.42f,
      0.38f, 0.84f, 2.0f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 4, 0.08f, 0.16f, 2.0f },
         { 3, 0.12f, 0.18f, 0.50f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .reedBoreType = 0, .reedStiff = -0.35f, .reedApert = 0.58f, .reedNoise = 0.09f, .reedBite = 0.94f,
        .resFamily = 1, .boreTonehole = 0.22f, .vibRateHz = 4.6f, .vibDepthCents = 0.0f, .exEnvAttMs = 40.0f,
        .exEnvDecMs = 380.0f, .exEnvSus = 0.94f, .exEnvRelMs = 120.0f, .exEqMidHz = 1300.0f, .exEqMidDb = 0.0f,
        .modalSlope = 1.40f, .bridgeHpfHz = 110.0f, .pickupDrive = 0.0f, .resEqMidHz = 900.0f, .resEqMidDb = 0.0f,
        .releaseScale = 0.72f, .bodyModeQ = 1.10f, .bodyModeGain = 1.05f, .directHpfHz = 95.0f, .directMicMix = 0.88f,
        .erMix = 0.36f, .eqScoopHz = 420.0f, .eqScoopDb = 0.00f, .eqAirBoost = 0.00f,
        .bodyIrId = 8, .bodyIrMix = 0.18f,
        .vibDelayMs = 190.0f, .exprSwell = 0.72f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.50f, .reverbDamp = 0.56f, .reverbMix = 0.20f } },
    // 10: Tenor Saxophone (True PASP Conical Bore + Upturned Brass Bell!)
    { "Tenor Saxophone", "WINDS", "PASP CONE BORE",
      "Expressive conical-bore brass saxophone with upturned bell formants & warm reed",
      1.00f, 1.00f, 0.47f, 0.50f,
      1.00f, 0.00f, 0.16f, 0.22f,
      0.36f, false,
      0.42f, 0.62f, 0.78f, 0.38f,
      0.48f, 0.44f, 0.48f,
      0.56f, 0.82f, -15.0f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 4, 0.10f, 0.18f, 2.0f },
         { 3, 0.12f, 0.16f, 0.52f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .reedBoreType = 1, .reedStiff = -0.36f, .reedApert = 0.56f, .reedNoise = 0.21f, .reedBite = 0.92f,
        .resFamily = 1, .boreTonehole = 0.10f, .vibRateHz = 5.1f, .vibDepthCents = 0.0f, .exEnvAttMs = 8.0f,
        .exEnvDecMs = 420.0f, .exEnvSus = 0.88f, .exEnvRelMs = 115.0f, .exEqMidHz = 1600.0f, .exEqMidDb = 0.0f,
        .modalSlope = 1.40f, .bridgeHpfHz = 90.0f, .pickupDrive = 0.0f, .resEqMidHz = 850.0f, .resEqMidDb = 0.0f,
        .releaseScale = 0.95f, .pitchEnvStartSt = -0.22f, .pitchEnvDecayMs = 105.0f, .pitchEnvCurve = -0.08f, .pitchEnvRelSt = -0.30f, .glideMs = 0.0f,
        .bodyModeQ = 1.00f, .bodyModeGain = 1.15f, .directHpfHz = 55.0f, .directMicMix = 0.82f, .erMix = 0.36f,
        .eqScoopHz = 450.0f, .eqScoopDb = 0.08f, .eqAirBoost = 0.12f,
        .bodyIrId = 9, .bodyIrMix = 0.55f,
        .vibDelayMs = 205.0f, .exprSwell = 0.85f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.48f, .reverbDamp = 0.54f, .reverbMix = 0.23f } },
    // 11: Concert Wood Flute (True PASP Open-Open Tube + Air-Jet Delay!)
    { "Concert Wood Flute", "WINDS", "PASP OPEN TUBE",
      "Self-oscillating open-open flute tube with embouchure air-jet, chiff & vibrato",
      0.00f, 1.00f, 0.34f, 0.30f,
      0.00f, 1.00f, 0.12f, 0.52f,
      0.14f, false,
      0.56f, 0.48f, 0.42f, 0.34f,
      0.12f, 0.32f, 0.46f,
      0.42f, 0.56f, -0.5f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 4, 0.08f, 0.15f, 2.0f },
         { 3, 0.10f, 0.20f, 0.55f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .resFamily = 1, .fluteJetRatio = 0.54f, .fluteJetNoise = 0.07f, .fluteJetFb = 0.56f, .fluteEndRefl = 0.52f,
        .boreTonehole = 0.06f, .vibRateHz = 5.2f, .vibDepthCents = 12.0f, .exEnvAttMs = 32.0f, .exEnvDecMs = 320.0f,
        .exEnvSus = 0.90f, .exEnvRelMs = 160.0f, .exEqMidHz = 2800.0f, .exEqMidDb = 0.0f, .modalSlope = 0.85f,
        .bridgeHpfHz = 140.0f, .pickupDrive = 0.0f, .resEqMidHz = 4500.0f, .resEqMidDb = -2.0f, .releaseScale = 0.65f,
        .bodyModeQ = 1.05f, .bodyModeGain = 0.85f, .directHpfHz = 80.0f, .directMicMix = 0.80f, .erMix = 0.30f,
        .eqScoopHz = 520.0f, .eqScoopDb = 0.14f, .eqAirBoost = 0.0f,
        .bodyIrId = 10, .bodyIrMix = 0.50f,
        .vibDelayMs = 160.0f, .exprSwell = 0.60f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.56f, .reverbDamp = 0.44f, .reverbMix = 0.22f } },
    // 12: Shakuhachi Bamboo Flute (Open Bamboo Tube + Meri/Kari Pitch Scoop!)
    { "Shakuhachi Bamboo", "WINDS", "PASP OPEN TUBE",
      "Breathy Japanese bamboo tube with edge turbulence, meri/kari pitch scoop & glide",
      0.00f, 1.00f, 0.54f, 0.46f,
      0.00f, 1.00f, 0.20f, 0.30f,
      0.26f, false,
      0.34f, 0.38f, 0.58f, 0.38f,
      0.06f, 0.28f, 0.56f,
      0.48f, 0.66f, -2.0f,
      {{ { 12, 0.20f, 0.18f, 2.0f }, { 4, 0.12f, 0.14f, 2.0f },
         { 3, 0.14f, 0.28f, 0.60f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .resFamily = 1, .fluteJetRatio = 0.46f, .fluteJetNoise = 0.27f, .fluteJetFb = 0.54f, .fluteEndRefl = 0.58f, .boreTonehole = 0.30f,
        .vibRateHz = 4.6f, .vibDepthCents = 18.0f,
        .exEnvAttMs = 85.0f, .exEnvDecMs = 300.0f, .exEnvSus = 0.88f, .exEnvRelMs = 160.0f,
        .exEqMidDb = 0.0f, .bridgeHpfHz = 140.0f, .pickupDrive = 0.0f, .resEqMidDb = 0.0f, .releaseScale = 0.78f,
        .pitchEnvStartSt = -0.45f, .pitchEnvDecayMs = 135.0f, .pitchEnvCurve = 0.25f, .pitchEnvRelSt = -0.25f, .pitchEnvVel = 0.40f, .glideMs = 42.0f,
        .directHpfHz = 120.0f, .directMicMix = 0.82f, .erMix = 0.34f, .eqScoopDb = 0.12f, .eqAirBoost = 0.16f,
        .vibDelayMs = 180.0f, .exprSwell = 0.45f, .fluteMuraiki = 0.45f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.68f, .reverbDamp = 0.44f, .reverbMix = 0.26f } },

    // 13: Concert Marimba
    { "Concert Marimba", "PERCUSSION", "MALLET + BAR",
      "Warm yarn-struck rosewood marimba bars with tight resonator tubes",
      0.00f, 0.00f, 0.72f, 0.46f,
      1.00f, 0.00f, 0.68f, 0.22f,
      0.34f, false,
      0.34f, 0.38f, 0.48f, 0.36f,
      0.12f, 0.42f, 0.54f,
      0.42f, 0.72f, -3.5f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.12f, 0.01f, 0.12f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .pickSnap = 0.90f, .pluckComb = 0.15f, .commutedMix = 0.28f, .strPolDetune = 0.4f, .strPolCoup = 0.04f,
        .exEnvAttMs = 3.5f, .exEnvDecMs = 45.0f, .exEnvSus = 0.72f, .exEnvRelMs = 120.0f, .exEqMidHz = 1200.0f,
        .exEqMidDb = 0.0f, .modalSlope = 1.20f, .bridgeHpfHz = 90.0f, .pickupDrive = 0.0f, .modalSpread = 0.35f,
        .barMetalMix = 0.0f, .resEqMidHz = 600.0f, .resEqMidDb = 0.0f, .releaseScale = 1.60f, .bodyModeQ = 1.15f,
        .bodyModeGain = 1.15f, .directHpfHz = 85.0f, .directMicMix = 0.85f, .erMix = 0.32f, .eqScoopHz = 420.0f,
        .eqScoopDb = 0.18f, .eqAirBoost = 0.12f,
        .magneticPickupMode = 0, .barGeometryMode = 0, .naturalRingOutOnRelease = true },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.42f, .reverbDamp = 0.58f, .reverbMix = 0.14f } },

    // 14: Glockenspiel & Bells (Solid Steel Euler-Bernoulli Bar Eigenmodes!)
    { "Glockenspiel & Bells", "PERCUSSION", "BANDED STEEL BAR",
      "Solid-steel struck glockenspiel bars (1 : 2.76 : 5.40 : 8.93) + Plate",
      0.00f, 0.00f, 0.68f, 0.78f,
      1.00f, 0.00f, 0.78f, 0.04f,
      0.28f, false,
      0.42f, 0.58f, 0.72f, 0.24f,
      0.32f, 0.54f, 0.72f,
      0.62f, 0.80f, -5.0f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.12f, 0.01f, 0.12f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .pickSnap = 1.15f, .exEnvAttMs = 1.2f, .exEnvDecMs = 38.0f, .exEnvSus = 0.84f, .exEnvRelMs = 200.0f,
        .exEqMidHz = 2200.0f, .exEqMidDb = 0.0f, .modalSlope = 1.40f, .bridgeHpfHz = 120.0f, .pickupDrive = 0.0f,
        .modalSpread = 0.35f, .barMetalMix = 1.0f, .resEqMidHz = 2200.0f, .resEqMidDb = 0.0f, .releaseScale = 2.00f,
        .bodyModeQ = 1.00f, .bodyModeGain = 0.45f, .directHpfHz = 140.0f, .directMicMix = 0.84f, .erMix = 0.28f,
        .eqScoopHz = 480.0f, .eqScoopDb = 0.12f, .eqAirBoost = 0.20f,
        .magneticPickupMode = 0, .barGeometryMode = 1 },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.72f, .reverbDamp = 0.28f, .reverbMix = 0.26f } },

    // 15: Taiko & Timpani
    { "Taiko & Timpani", "PERCUSSION", "PITCH-DROP DRUM",
      "Heavy felt-beater orchestral kettle & taiko drum with tension pitch drop",
      0.00f, 0.00f, 0.72f, 0.42f,
      1.00f, 1.00f, 0.24f, 0.16f,
      0.16f, false,
      0.78f, 0.72f, 0.58f, 0.52f,
      0.42f, 0.40f, 0.56f,
      0.34f, 0.84f, -8.5f,
      {{ { 0, 0.00f, 0.15f, 2.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.14f, 0.01f, 0.18f }, { 9, 0.12f, 0.60f, 0.35f } }},
      { .pickSnap = 0.85f, .pluckPos = 0.24f, .exEnvAttMs = 1.8f, .exEnvDecMs = 65.0f, .exEnvSus = 0.22f,
        .exEnvRelMs = 180.0f, .exEqMidHz = 1600.0f, .exEqMidDb = 0.0f, .modalSlope = 0.90f, .bridgeHpfHz = 45.0f,
        .pickupDrive = 0.0f, .membDropSt = 1.50f, .membDecayMs = 75.0f, .resEqMidHz = 600.0f, .resEqMidDb = 0.0f,
        .releaseScale = 1.80f, .bodyModeQ = 1.15f, .bodyModeGain = 0.95f, .directHpfHz = 28.0f, .directMicMix = 0.90f,
        .erMix = 0.38f, .eqScoopHz = 480.0f, .eqScoopDb = 0.15f, .eqAirBoost = 0.15f,
        .magneticPickupMode = 0, .membraneArticulation = -1, .membraneCongaMix = 0.0f, .naturalRingOutOnRelease = true },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.68f, .reverbDamp = 0.52f, .reverbMix = 0.23f } },

    // 16: Hand Drum / Conga
    { "Hand Drum / Conga", "PERCUSSION", "MEMBRANE DRUM",
      "Dry wooden-shell conga/djembe with crisp palm slap & pitch bend",
      0.00f, 0.00f, 0.82f, 0.44f,
      1.00f, 1.00f, 0.06f, 0.48f,
      0.14f, false,
      0.34f, 0.38f, 0.56f, 0.36f,
      0.06f, 0.14f, 0.38f,
      0.48f, 0.88f, -10.5f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.16f, 0.01f, 0.10f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .pickSnap = 1.05f, .exEnvDecMs = 8.0f, .exEqMidDb = 0.0f, .modalSlope = 1.80f,
        .bridgeHpfHz = 62.0f, .pickupDrive = 0.0f, .membDropSt = 2.60f, .membDecayMs = 28.0f,
        .resEqMidHz = 310.0f, .resEqMidDb = 2.0f,
        .bodyModeGain = 0.95f, .directHpfHz = 55.0f, .directMicMix = 0.88f, .erMix = 0.30f,
        .eqScoopHz = 580.0f, .eqScoopDb = 0.15f, .eqAirBoost = 0.14f,
        .magneticPickupMode = 0, .membraneArticulation = -1, .membraneCongaMix = 1.0f },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.30f, .reverbDamp = 0.65f, .reverbMix = 0.14f } },

    // 17: Tibetan Gong (4-Stage Dispersive von Karman Bronze Plate!)
    { "Tibetan Gong", "PERCUSSION", "VON KARMAN PLATE",
      "Deep bronze tam-tam with 4-stage allpass dispersion & metallic bloom",
      0.00f, 0.00f, 0.76f, 0.50f,
      0.00f, 1.00f, 0.62f, 0.03f,
      0.38f, false,
      0.72f, 0.84f, 0.80f, 0.84f,
      0.20f, 0.30f, 0.88f,
      0.66f, 0.52f, -9.5f,
      {{ { 12, 0.24f, 0.14f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.18f, 0.04f, 0.40f }, { 9, 0.16f, 0.55f, 0.45f } }},
      { .pickSnap = 0.95f, .exEnvAttMs = 3.0f, .exEnvDecMs = 120.0f, .exEnvSus = 0.72f, .exEnvRelMs = 140.0f,
        .exEqMidHz = 2000.0f, .exEqMidDb = 0.0f, .modalSlope = 1.35f, .bridgeHpfHz = 70.0f, .pickupDrive = 0.0f,
        .modalSpread = 0.32f, .plateShimmer = 0.95f, .plateDispStages = 3, .resEqMidHz = 2400.0f, .resEqMidDb = 0.0f,
        .releaseScale = 2.40f, .bodyModeQ = 0.90f, .bodyModeGain = 0.75f, .directHpfHz = 35.0f, .directMicMix = 0.88f,
        .erMix = 0.40f, .eqScoopHz = 520.0f, .eqScoopDb = 0.15f, .eqAirBoost = 0.18f,
        .magneticPickupMode = 0, .naturalRingOutOnRelease = true },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.82f, .reverbDamp = 0.30f, .reverbMix = 0.28f } },

    // 18: Vintage Tine Piano (Clamped-Free Cantilever Tine 1:6.27:17.55 + Neoprene Hammer + Magnetic Pickup Bark!)
    { "Vintage Tine Piano", "HYBRID", "CANTILEVER TINE",
      "1973 vintage cantilever tine electric piano with neoprene rubber hammer & magnetic bark",
      0.00f, 0.00f, 0.78f, 0.62f,
      1.00f, 0.00f, 0.06f, 0.12f,
      0.16f, false,
      0.34f, 0.52f, 0.40f, 0.46f,
      0.05f, 0.18f, 0.64f,
      0.50f, 0.82f, -0.5f,
      {{ { 12, 0.22f, 0.44f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.18f, 0.01f, 0.24f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .pickSnap = 0.95f, .exEnvDecMs = 6.5f, .exEqMidDb = 0.0f, .modalSlope = 1.15f,
        .bridgeHpfHz = 65.0f, .pickupDrive = 1.45f, .barMetalMix = 0.0f,
        .resEqMidHz = 1150.0f, .resEqMidDb = 2.0f,
        .releaseScale = 0.82f, .bodyModeGain = 0.75f, .directHpfHz = 55.0f,
        .eqScoopHz = 280.0f, .eqScoopDb = 0.18f, .eqAirBoost = 0.22f,
        .magneticPickupMode = 1, .barGeometryMode = 2 },
      { .chorusOn = true, .chorusRate = 0.52f, .chorusDepth = 0.36f, .chorusMix = 0.30f,
        .reverbOn = true, .reverbType = 0, .reverbSize = 0.48f, .reverbDamp = 0.52f, .reverbMix = 0.16f } },
    // 19: Bowed Tibetan Singing Bowl (True PASP Doubly-Curved Shell + Rotational Doublet Beating!)
    { "Bowed Tibetan Bowl", "HYBRID", "PASP BELL SHELL",
      "Rim-rubbed bronze singing bowl with doubly-curved shell modes & rotational wah-wah",
      0.90f, 0.00f, 0.68f, 0.62f,
      1.00f, 0.00f, 0.25f, 0.10f,
      0.32f, false,
      0.38f, 0.62f, 0.58f, 0.54f,
      0.32f, 0.38f, 0.82f,
      0.42f, 0.72f, 4.0f,
      {{ { 12, 0.28f, 0.16f, 0.0f }, { 0, 0.00f, 0.14f, 2.0f },
         { 3, 0.12f, 0.35f, 0.65f }, { 9, 0.14f, 0.55f, 0.45f } }},
      { .resFamily = 2, .shellShape = 0.05f, .vibRateHz = 4.2f, .vibDepthCents = 4.5f, .exEnvAttMs = 120.0f,
        .exEnvDecMs = 240.0f, .exEnvSus = 0.94f, .exEnvRelMs = 450.0f, .exEqMidHz = 1400.0f, .exEqMidDb = 0.0f,
        .modalSlope = 1.15f, .bridgeHpfHz = 70.0f, .pickupDrive = 0.0f, .modalSpread = 0.45f, .resEqMidHz = 2200.0f,
        .resEqMidDb = 0.0f, .releaseScale = 2.40f, .bodyModeQ = 1.05f, .bodyModeGain = 1.10f, .directHpfHz = 40.0f,
        .directMicMix = 0.80f, .erMix = 0.34f, .eqScoopHz = 450.0f, .eqScoopDb = 0.0f, .eqAirBoost = 0.12f,
        .magneticPickupMode = 0, .naturalRingOutOnRelease = true },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.78f, .reverbDamp = 0.30f, .reverbMix = 0.28f } },
    // 20: Choir Vocal Tract (True PASP 8-Section Kelly-Lochbaum Articulated Vocal Tract!)
    { "Choir Vocal Tract", "HYBRID", "KELLY-LOCHBAUM",
      "8-section scattering vocal tract with glottal pulse & morphable A-E-I-O-U vowels",
      0.00f, 1.00f, 0.64f, 0.62f,
      0.00f, 0.00f, 0.25f, 0.18f,
      0.30f, false,
      0.52f, 0.54f, 0.68f, 0.58f,
      0.24f, 0.32f, 0.78f,
      0.50f, 0.64f, -2.5f,
      {{ { 8, 0.24f, 0.18f, 0.0f }, { 4, 0.08f, 0.15f, 1.0f },
         { 0, 0.00f, 0.38f, 0.65f }, { 0, 0.00f, 0.60f, 0.50f } }},
      { .reedNoise = 0.12f, .resFamily = 2, .vocalVowel = 0.12f,
        .vibRateHz = 5.3f, .vibDepthCents = 13.0f,
        .exEnvAttMs = 150.0f, .exEnvDecMs = 280.0f, .exEnvSus = 0.92f, .exEnvRelMs = 200.0f,
        .exEqMidDb = 0.0f, .pickupDrive = 0.0f, .resEqMidDb = 0.0f,
        .releaseScale = 0.95f, .bodyModeGain = 0.85f,
        .vibDelayMs = 180.0f, .exprSwell = 0.45f, .magneticPickupMode = 0 },
      { .chorusOn = true, .chorusRate = 0.45f, .chorusDepth = 0.22f, .chorusMix = 0.18f,
        .reverbOn = true, .reverbType = 1, .reverbSize = 0.76f, .reverbDamp = 0.38f, .reverbMix = 0.30f } },

    // 21: Handpan (Doubly-Curved Harmonic Dome + Sub-Gu Shell Resonance!)
    { "Handpan", "PERCUSSION", "PASP HANDPAN",
      "Tuned steel handpan dome with 1:2:3 harmonic dimple, sub-Gu air cavity & bloom",
      0.00f, 0.00f, 0.64f, 0.56f,
      1.00f, 0.00f, 0.25f, 0.18f,
      0.22f, false,
      0.44f, 0.52f, 0.54f, 0.48f,
      0.14f, 0.24f, 0.72f,
      0.48f, 0.76f, -2.5f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.12f, 0.02f, 0.20f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .pickSnap = 0.32f, .resFamily = 2, .shellShape = 0.50f,
        .exEnvDecMs = 9.0f, .exEqMidDb = 0.0f, .modalSlope = 0.88f, .pickupDrive = 0.0f, .modalSpread = 0.52f,
        .resEqMidDb = 0.0f, .releaseScale = 1.65f, .bodyModeGain = 0.92f,
        .magneticPickupMode = 0, .naturalRingOutOnRelease = true },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.64f, .reverbDamp = 0.38f, .reverbMix = 0.24f } },

    // 22: Terracotta Ocarina (Coupled Helmholtz Air-Spring Cavity + Clay Shell!)
    { "Terracotta Ocarina", "WINDS", "PASP HELMHOLTZ",
      "Self-oscillating clay Helmholtz vessel with pure woody whistle & breath chiff",
      0.00f, 1.00f, 0.58f, 0.44f,
      0.00f, 1.00f, 0.24f, 0.35f,
      0.18f, false,
      0.52f, 0.42f, 0.56f, 0.32f,
      0.10f, 0.22f, 0.52f,
      0.62f, 0.72f, 2.5f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 4, 0.06f, 0.16f, 2.0f },
         { 3, 0.10f, 0.20f, 0.52f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .resFamily = 2, .fluteJetNoise = 0.22f, .vesselPort = 0.54f, .vibRateHz = 5.2f, .vibDepthCents = 8.0f,
        .exEnvAttMs = 30.0f, .exEnvDecMs = 360.0f, .exEnvSus = 0.94f, .exEnvRelMs = 140.0f, .exEqMidHz = 2200.0f,
        .exEqMidDb = 0.0f, .modalSlope = 1.15f, .bridgeHpfHz = 160.0f, .pickupDrive = 0.0f, .resEqMidHz = 2400.0f,
        .resEqMidDb = 0.0f, .releaseScale = 0.65f, .pitchEnvStartSt = 0.0f, .pitchEnvDecayMs = 24.0f, .glideMs = 0.0f,
        .bodyModeQ = 1.00f, .bodyModeGain = 0.85f, .directHpfHz = 180.0f, .directMicMix = 0.78f, .erMix = 0.32f,
        .eqScoopHz = 360.0f, .eqScoopDb = 0.15f, .eqAirBoost = 0.20f,
        .vibDelayMs = 160.0f, .exprSwell = 0.40f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.56f, .reverbDamp = 0.46f, .reverbMix = 0.22f } },
    // 23: Sitar Jawari Spring (8-Stage Allpass Dispersive Spring + Curved Jawari Bridge!)
    { "Sitar Jawari Spring", "STRINGS", "PASP SPRING/JAWARI",
      "Dispersive allpass waveguide with curved sitar jawari shimmer & sympathetic drones",
      0.00f, 0.00f, 0.72f, 0.74f,
      1.00f, 1.00f, 0.25f, 0.16f,
      0.28f, false,
      0.48f, 0.54f, 0.62f, 0.46f,
      0.16f, 0.26f, 0.68f,
      0.46f, 0.76f, -0.5f,
      {{ { 0, 0.00f, 0.20f, 0.0f }, { 0, 0.00f, 0.20f, 2.0f },
         { 4, 0.14f, 0.02f, 0.22f }, { 0, 0.00f, 0.40f, 0.40f } }},
      { .pickSnap = 0.85f, .pluckPos = 0.14f, .pluckComb = 0.75f,
        .resFamily = 2, .springDisp = 0.34f,
        .vibRateHz = 4.3f, .vibDepthCents = 5.0f, .exEnvDecMs = 9.0f, .exEqMidDb = 0.0f, .pickupDrive = 0.0f, .resEqMidDb = 0.0f, .releaseScale = 1.38f,
        .pitchEnvStartSt = 0.49f, .pitchEnvDecayMs = 92.0f, .pitchEnvCurve = -0.35f, .glideMs = 38.0f,
        .bodyModeGain = 1.05f, .eqAirBoost = 0.24f, .vibDelayMs = 165.0f,
        .magneticPickupMode = 0, .naturalRingOutOnRelease = true },
      { .reverbOn = true, .reverbType = 0, .reverbSize = 0.58f, .reverbDamp = 0.44f, .reverbMix = 0.27f } },
    // 24: Four-valve contrabass tuba
    { "Orchestral Tuba", "BRASS", "PASP BASS TUBA",
      "Four-valve contrabass tuba. Overlap to slur, lift for a new attack. CC11 expression, CC2 breath, CC1 vibrato.",
      1.00f, 1.00f, 0.72f, 0.42f,
      1.00f, 1.00f, 0.25f, 0.30f,
      0.25f, false,
      0.70f, 0.60f, 0.72f, 0.48f,
      0.30f, 0.26f, 0.52f,
      0.55f, 0.74f, -6.0f,
      {},
      { .reedNoise = 0.14f, .resFamily = 1, .brassLipTension = 1.00f, .brassBellFlare = 0.10f, .brassShock = 0.64f,
        .boreTonehole = 0.0f, .vibRateHz = 4.5f, .vibDepthCents = 4.8f, .exEnvAttMs = 11.0f, .exEnvDecMs = 480.0f,
        .exEnvSus = 0.92f, .exEnvRelMs = 150.0f, .exEqMidDb = 0.0f, .bridgeHpfHz = 40.0f, .pickupDrive = 0.0f,
        .resEqMidDb = 0.0f, .releaseScale = 0.95f, .glideMs = 0.0f, .bodyModeGain = 0.90f,
        .directHpfHz = 20.0f, .directMicMix = 0.85f, .erMix = 0.35f, .eqScoopDb = 0.0f, .eqAirBoost = 0.0f,
        .vibDelayMs = 380.0f, .exprSwell = 0.52f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbType = 1, .reverbSize = 0.68f, .reverbDamp = 0.54f, .reverbMix = 0.22f } },
    // 25: Concert Grand. XY controls felt / strike distance and unison / board.
    { "Concert Grand Piano", "KEYS", "FELT + STRINGS",
      "Felt hammers, coupled unisons and a resonant spruce board. Sustain with CC64, sostenuto with CC66 and soft pedal with CC67.",
      0.50f, 0.46f, 0.60f, 0.50f,
      0.32f, 0.52f, 0.40f, 0.31f,
      0.35f, false,
      0.60f, 0.68f, 0.36f, 0.76f,
      0.23f, 0.18f, 0.84f,
      0.52f, 0.68f, -3.0f,
      {},
      { .resFamily = 3, .bodyModeGain = 0.54f, .directHpfHz = 22.0f, .directMicMix = 0.94f,
        .erMix = 0.28f, .eqScoopDb = 0.08f, .eqAirBoost = 0.10f, .magneticPickupMode = 0 },
      { .reverbOn = true, .reverbSize = 0.64f, .reverbDamp = 0.33f, .reverbMix = 0.26f } }
}};

} // namespace chimerax
