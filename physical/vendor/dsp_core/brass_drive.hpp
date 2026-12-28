#pragma once
#include <cstdint>

namespace chimera::perf {
// ============================================================================
// Brass Instrument Acoustic Geometry Classification
// ============================================================================
enum class BrassInstrumentType : uint8_t {
    Trumpet = 0,     // ~1.4 m tube, fundamental ~116.5 Hz (Bb2), crisp dental tongue, bright flare
    FrenchHorn = 1,  // ~3.7 m narrow conical tube, fundamental ~43.7..58.3 Hz, high harmonic slots 6..14
    Trombone = 2,    // ~2.7 m wide cylindrical slide bore, fundamental ~58.3 Hz (Bb1), continuous slide
    Tuba = 3         // BBb/CC contrabass, wide cone, four valves
};

} // namespace chimera::perf

namespace chimerax::dsp {

// State passed from the lip and tongue motors to the bore on each sample.
struct BrassEmbouchureDrive {
    bool active = false;             // false => standalone/legacy behavior
    double actualLipHz = 0.0;        // >0 drives lip natural frequency independently of bore Hz
    double mouthPressureScale = 1.0; // Multiplier from lung pressure + tongue valve + seal buildup
    double tongueOpen = 1.0;         // 0=sealed against teeth, 1=open airway (2-15ms motor)
    double tongueBurstBoost = 0.0;   // Instantaneous dental tongue-release velocity burst (0..2)
    double equilibriumBias = 0.0;    // Shift to resting lip opening bias (-0.18..+0.18)
    double lipQScale = 1.0;          // Multiplier on lip resonance Q (0.70..1.45)
    double slotCompetition = 0.0;    // 0..1 bore harmonic mode-slot resistance (Horn high reg & LipSlur)
    double burgersBreathMod = 0.0;   // Breath-coupled modulation of Burgers steepening (-0.30..+0.30)
    double brillianceBias = 0.0;     // Embouchure focus shift on bell radiation (-0.25..+0.25)
    bool holdBoreLength = false;     // True during pure LipSlur when bore retains fixed tube length
    double fixedBoreHz = 0.0;        // Fixed bore resonance frequency (Hz) during LipSlur
    double tongueStopLoss = 0.0;     // Additional dissipation at full tongue closure
    double tonguedOnset = 0.0;      // Lip settling after release of a tongue seal
    using Type = chimera::perf::BrassInstrumentType;
    Type instrument = Type::Trumpet;
    double tubeFundamentalHz = 0.;   // Fingered spacing before tuning or slide motion
    double targetHz = 0.;            // Concert score pitch before lip motion
    double lipSetting = 1.;          // Manual lip tension relative to the player's neutral setting
    double tuning = 1.;              // Master tuning and MIDI pitch bend
    bool continuousSlide = false;    // The slide moves the stored wave with it
    double slideRatio = 1.;          // Current / final slide pitch, from the bore motor
};

} // namespace chimerax::dsp
