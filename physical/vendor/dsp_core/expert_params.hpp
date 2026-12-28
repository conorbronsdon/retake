#pragma once

namespace chimerax::dsp {

enum class ResonatorTopology : int {
    Parallel = 0,         // Waveguide + 2D Surface/Banded in parallel (default)
    WaveguideToModal = 1, // Waveguide feeds 2D Surface in series
    ModalToWaveguide = 2  // 2D Surface excites Waveguide in series
};

enum class BodyTopology : int {
    Parallel = 0, // Direct + 6-Wall ER + 8-Ch Mesh + 4-Mode Body in parallel (default)
    Series   = 1, // Resonator -> 4-Mode Body/Vocal -> 8-Ch Mesh + ER -> Output
    Bypass   = 2  // Bypass entire 3D Acoustic Body
};

enum class SympSource : int {
    Mesh8Ch   = 0, // 8-Ch Hadamard internal mesh sum (default)
    BodyModes = 1, // 4-Mode resonant body / vocal formants
    PostOut   = 2  // Post-cavity stereo output (bounded)
};

enum class FollowerSource : int {
    PostVoices = 0, // Sum of all 12 voices (default)
    PostCavity = 1, // Post-3D Body output
    Exciter    = 2  // Raw exciter energy
};

// Explicit per-note physical articulation intent codes (used by DemoMidiPlayer & ChimeraEngine::noteOnWithArticulation).
// Values 0..20 match chimera::perf::ArticulationIntent 1-to-1; -1 = Auto (legacy inference).
enum class ArticulationCode : int {
    Auto           = -1,
    Default        = 0,
    Legato         = 1,
    Staccato       = 2,
    Accent         = 3,
    Marcato        = 4,
    Tenuto         = 5,
    Spiccato       = 6,
    SulPonticello  = 7,
    SulTasto       = 8,
    TonguedTa      = 9,
    TonguedDa      = 10,
    TonguedKa      = 11,
    BreathHa       = 12,
    CongaBass      = 13,
    CongaOpen      = 14,
    CongaMuted     = 15,
    CongaSlap      = 16,
    HammerOn       = 17,
    PullOff        = 18,
    PalmMute       = 19,
    Harmonic       = 20,
    // Extended physical transition intents (>= chimera::perf::ArticulationIntent::Count)
    LipSlur        = 21,
    SlideLegato    = 22,
    BowReversal    = 23,
    BowStringCross = 24,
    FluteMuraiki   = 25
};

// Complete deep-tuning, PASP physical parameters, and live signal-chain patching state.
struct ExpertParams {
    // --- DSP Chain Module Enables (Live Patchbay Toggles) ---
    bool enableWaveguide  = true;
    bool enableModal      = true;
    bool enableDirectMic  = true;
    bool enableEarlyRefl  = true;
    bool enableMesh8Ch    = true;
    bool enableBodyModes  = true;
    bool enableClarityEq  = true;
    bool enableCeiling    = true;
    bool enableSympBridge = true;

    // --- DSP Chain Routing / Patching Wires ---
    int resonatorFamily     = 0;    // 0=SOLID (String/Tine/Plate/Membrane), 1=AIR BORE (Cyl/Cone/Flute/Brass), 2=VOCAL & SHELL, 3=PIANO
    int resonatorTopology   = 0;    // 0=Parallel, 1=WG->2D, 2=2D->WG
    int bodyTopology        = 0;    // 0=Parallel, 1=Series, 2=Bypass
    int sympSource          = 0;    // 0=Mesh8Ch, 1=BodyModes, 2=PostOut
    int followerSource      = 0;    // 0=PostVoices, 1=PostCavity, 2=Exciter
    double exciterDirectTap = 0.0;  // 0..1 raw exciter feed straight to 3D Body
    double bowVelFeedback   = 0.18; // 0..1 bow-junction / banded-waveguide velocity feedback

    // --- PASP Pluck & EKS String Micro-Physics ---
    double pickSnapScale    = 1.0;    // 0..2.0 pick/mallet articulation ratio
    double pluckPos         = 0.22;   // 0.05..0.50 PASP pick-position comb filter beta
    double pluckCombDepth   = 0.45;   // 0..0.95 strength of pick-position spectral notches
    double pickDir          = 0.0;    // -1..+1 downstroke vs upstroke brightness tilt
    double commutedBodyMix  = 0.22;   // 0..1.0 commuted wooden soundboard pluck coloration
    double strPolDetuneCt   = 1.6;    // 0..15.0 cents detune between vertical & horizontal string planes
    double strPolCoupling   = 0.10;   // 0..0.40 bridge polarization coupling (two-stage guitar decay!)
    double strPolDampRatio  = 0.68;   // 0.30..1.0 horizontal plane relative damping (longer tail)

    // --- PASP Self-Oscillating Bowed String (Friedlander/Smith Junction) ---
    double bowPosBeta       = 0.127;  // 0.06..0.42 bow-to-bridge ratio (sul ponticello <-> sul tasto)
    double bowSlope         = 5.2;    // 1.5..12.0 Friedlander friction curve slope (bow pressure)
    double bowOffset        = 0.0;    // -0.25..+0.25 friction stick-slip bias
    double bowRosinScale    = 1.0;    // 0..2.0 horsehair rosin micro-friction noise
    double bowHpfRatio      = 1.15;   // 0.5..3.0 bridge/bow radiation highpass ratio

    // --- PASP Single-Reed Woodwind Bore (Clarinet / Sax / Oboe) ---
    int reedBoreType        = 0;      // 0 = Cylindrical Clarinet (-1 bell, odd harmonics), 1 = Conical Sax/Oboe (all harmonics)
    double reedStiffness    = -0.44;  // -1.20..-0.15 reed reflection table slope m
    double reedAperture     = 0.72;   // 0.25..0.96 resting reed opening offset b
    double reedNoise        = 0.08;   // 0..0.45 air edge turbulence around reed
    double grainRateScale   = 1.0;    // 0.25..3.0 Reed Bite / Harmonic Push

    // --- PASP Air-Jet Flute / Shakuhachi (Jet Delay + Cubic x^3 - x) ---
    double fluteJetRatio    = 0.48;   // 0.15..0.68 embouchure jet delay ratio L_jet / L_bore
    double fluteJetNoise    = 0.14;   // 0..0.55 breath turbulence (concert flute <-> shakuhachi)
    double fluteJetFb       = 0.52;   // 0.20..0.85 jet-to-bore feedback gain
    double fluteEndRefl     = 0.56;   // 0.35..0.92 open-end bore reflection coefficient
    double fluteEmbAngle    = 0.0;    // -1..+1 continuous meri/kari embouchure angle (flute/shakuhachi)
    double fluteMuraiki     = 0.0;    // 0..1 explosive muraiki breath attack intensity

    // --- PASP Brass Lip-Reed + Flared Bell & Wind Bore Acoustic Physics ---
    double brassLipTension  = 1.02;   // 0.70..1.45 lip-reed resonance tuning ratio (overblows harmonics!)
    double brassBellFlare   = 0.55;   // 0..1.0 French Horn dark bell <-> bright Trumpet bell cutoff f_bell
    double brassShock       = 0.45;   // 0..1.0 Hirschberg nonlinear shock-wave brassiness (p/mp -> ff flare)
    int brassMute           = 0;      // 0=Open, 1=Straight, 2=Cup, 3=Harmon
    double boreTonehole     = 0.35;   // 0..1.0 woodwind tonehole lattice radiation & brightness

    // --- PASP Vocal Tract, Curved Bell/Shell, Helmholtz Vessel & Dispersive Spring ---
    double vocalVowel       = 0.0;    // 0..1.0 Kelly-Lochbaum vowel morph (/a/ -> /e/ -> /i/ -> /o/ -> /u/)
    double vocalNasal       = 0.0;    // 0..1.0 Fant/Story 3-section nasal side-branch coupling
    double shellShape       = 0.50;   // 0..1.0 Curved shell: 0=Singing Bowl, 0.5=Handpan, 1.0=Cathedral Bell
    double vesselPort       = 0.45;   // 0..1.0 Helmholtz vessel port openness (Udu bend & Ocarina chiff)
    double springDisp       = 0.45;   // 0..1.0 Allpass helical spring dispersion / Sitar jawari bridge shimmer

    // --- Shared Exciter Vibrato, Velocity & Extended ADSR + Exciter EQ ---
    double vibRateHz        = 5.4;    // 1.0..12.0 Hz
    double vibDepthCents    = 6.57;   // 0..100 cents (synchronized to ALL waveguides!)
    double velToTone        = 0.30;   // 0..1.0 dynamic level lowpass H_d(z)
    double exEnvAttackMs    = 140.0;  // 1..1500 ms
    double exEnvDecayMs     = 6.0;    // 5..3000 ms (extended exciter decay)
    double exEnvSustain     = 1.0;    // 0..1.0
    double exEnvReleaseMs   = 95.0;   // 10..3000 ms
    double exHpfHz          = 20.0;   // 20..800 Hz (Exciter EQ HPF)
    double exEqMidHz        = 1200.0; // 180..6000 Hz (Exciter EQ Mid freq)
    double exEqMidDb        = 0.0;    // -12..+12 dB (Exciter EQ Mid gain)

    // --- Resonator, Banded Metal Bars, Plates & Drums + Resonator EQ ---
    double radiationTilt    = 0.58;   // 0..1.2
    double modalDecaySlope  = 1.0;    // 0..2.0
    double pickupPosL       = 0.19;   // 0.05..0.48
    double pickupPosR       = 0.29;   // 0.05..0.48
    double bridgeHpfHz      = 150.0;  // 40..600 Hz
    double pickupDriveScale = 1.0;    // 0..2.0
    double membraneDropSt   = 2.11;   // 0..7.0 semitones
    double membDropDecayMs  = 36.0;   // 10..200 ms membrane strike tension decay
    double modalSpread      = 0.24;   // 0..0.90 stereo spread across bands/lines
    double barMetalMix      = -1.0;   // <0 = auto from stiffness, 0..1 = explicit banded steel bar override
    double plateShimmerAmt  = 1.0;    // 0..2.0 von Karman nonlinear bronze plate shimmer
    int plateDispStages     = 4;      // 1..4 allpass dispersion stages on bronze plate
    double resEqMidHz       = 1400.0; // 180..6000 Hz (Resonator EQ Mid freq)
    double resEqMidDb       = 0.0;    // -12..+12 dB (Resonator EQ Mid gain)

    // --- Coupling & Voice Physics ---
    double sympHpfHz        = 380.0;  // 60..1400 Hz
    double sympDriveScale   = 1.0;    // 0..2.0
    double releaseScale     = 1.0;    // 0.15..3.0
    double keyPanWidth      = 0.28;   // 0..1.0
    double pitchBendRange   = 2.0;    // 1..12 semitones
    double tuningCents      = 0.0;    // -100..+100 cents
    double humanize         = 0.30;   // 0..1.0 stochastic per-note & continuous 1/f acoustic humanization

    // --- Pitch Curve Envelope & Portamento Glide (Unified across ALL Waveguides!) ---
    double pitchEnvStartSt  = 0.0;    // -24..+24 semitones attack/start pitch offset (cents near 0!)
    double pitchEnvDecayMs  = 35.0;   // 5..2000 ms pitch envelope settle time
    double pitchEnvCurve    = -0.45;  // -1.0 (snappy exp) .. 0.0 (linear) .. +1.0 (slow S-hold)
    double pitchEnvRelSt    = 0.0;    // -12..+12 semitones release pitch sag/droop on key-off
    double pitchEnvVel      = 0.50;   // 0..1.0 velocity scaling on attack pitch depth
    double glideTimeMs      = 0.0;    // 0..800 ms exponential portamento / legato pitch glide

    // --- 3D Body Geometry, Formants & Direct/ER Mix ---
    double bodyModeQScale   = 1.0;    // 0.3..3.0
    double bodyModeGain     = 1.0;    // 0..2.0
    double vocalFormantQ    = 6.0;    // 2.0..14.0
    double vocalShift       = 1.0;    // 0.60..1.65
    double directHpfHz      = 72.0;   // 20..300 Hz
    double directMicMix     = 1.0;    // 0..1.0 Direct Mic level
    double erMix            = 0.55;   // 0..1.0 6-Wall Early Reflections mix

    // --- Explicit Physical Components Decoupling (Phase 2A) ---
    int magneticPickupMode      = -1;   // -1=Auto (Rhodes-only isolation), 0=Off, 1=On -> MorphResonator::BarPhysics
    int barGeometryMode         = -1;   // -1=Auto, 0=FreeFreeWood/Marimba, 1=FreeFreeMetal/Glock, 2=Cantilever/Rhodes
    int membraneArticulation    = -1;   // -1=Auto, 0=Bass, 1=Open, 2=Muted, 3=Slap -> MorphResonator::setMembraneArticulation
    double membraneCongaMix     = -1.0; // <0=Auto from membraneDropSt, 0..1 explicit Timpani<->Conga family
    bool naturalRingOutOnRelease = false; // true: Harp/Gong/Bowl/Handpan/Sitar ring out naturally on note-off unless damper/CC67

    // --- Clarity EQ & Ceiling ---
    double eqScoopHz        = 280.0;  // 100..900 Hz
    double eqScoopDepth     = 0.32;   // 0..0.90
    double eqAirHz          = 3800.0; // 1800..10000 Hz
    double eqAirBoost       = 0.24;   // 0..1.0
    double ceilingThresh    = 3.9810717055349722; // linear (+12 dBFS default)

    // --- Chimera v2 Performer Profile, Mic Position & Musician-Oriented Macros ---
    // Neutral defaults (-1.0 unset / 0.5 APVTS center) preserve bit-exact legacy behavior until enabled!
    int performerProfile    = 0;      // 0=ClassicalSoloist, 1=OrchestralSection, 2=JazzImproviser, 3=DelicateChamber, 4=AggressiveContemporary, 5=Beginner
    int micPosition         = 1;      // 0=Bridge, 1=Body, 2=Player, 3=Audience, 4=Room
    double perfEffort       = -1.0;   // <0 or 0.5 = neutral; 0..1 dynamic musical effort (pp..ff)
    double perfTouch        = -1.0;   // <0 or 0.5 = neutral; 0..1 articulation crispness / contact bite
    double perfPosition     = -1.0;   // <0 or 0.5 = neutral; 0..1 playing point (sul tasto/center <-> sul pont/edge)
    double perfMovement     = -1.0;   // <0 or 0.5 = neutral; 0..1 phrase motion / bow & breath flow
    double perfExpression   = -1.0;   // <0 or 0.5 = neutral; 0..1 expressive depth (swell, vibrato, shading)
    double perfPrecision    = -1.0;   // <0 or 0.5 = neutral; 0..1 motor / intonation / timing precision
    double perfResonance    = -1.0;   // <0 or 0.5 = neutral; 0..1 acoustic body & sympathetic resonance bloom
    double perfPerspective  = -1.0;   // <0 or 0.5 = neutral; 0..1 listener distance / room perspective
};

} // namespace chimerax::dsp
