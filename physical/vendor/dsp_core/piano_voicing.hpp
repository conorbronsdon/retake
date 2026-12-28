#pragma once
namespace chimerax::dsp::piano_model {
#define CHIMERAX_VALUE(id, lo, hi, neutral) inline constexpr double id(int = 21) noexcept { return neutral; }
#define CHIMERAX_SCALE(id, lo, hi) CHIMERAX_VALUE(id, lo, hi, 1.)

namespace voicing {
CHIMERAX_SCALE(hammer_stiffness, 0.60, 1.50);
CHIMERAX_SCALE(hammer_mass, 0.75, 1.25);
CHIMERAX_SCALE(contact_width, 0.50, 1.50);
CHIMERAX_SCALE(strike_position, 0.85, 1.15);
CHIMERAX_SCALE(velocity_hardening, 0.65, 1.35);
CHIMERAX_SCALE(high_damping, 0.50, 1.60);
CHIMERAX_SCALE(fundamental_radiation, 0.40, 2.00);
CHIMERAX_SCALE(radiation_cutoff, 0.50, 1.60);
CHIMERAX_SCALE(hammer_speed, 0.75, 1.25);
CHIMERAX_SCALE(hysteresis, 0.50, 1.50);
CHIMERAX_SCALE(compression_exponent, 0.85, 1.15);
CHIMERAX_SCALE(mode_loss, 0.50, 1.50);
CHIMERAX_SCALE(bridge_loss, 0.50, 1.50);
CHIMERAX_SCALE(differential_loss, 0.50, 1.50);
CHIMERAX_SCALE(unison_spread, 0.00, 2.00);
CHIMERAX_SCALE(dispersion, 0.50, 1.50);
CHIMERAX_SCALE(axial_gain, 0.00, 2.00);
CHIMERAX_SCALE(bridge_rocking, 0.00, 2.00);
CHIMERAX_SCALE(mobility, 0.50, 1.35);
CHIMERAX_SCALE(damper_loss, 0.50, 1.50);
CHIMERAX_SCALE(wire_gain, 0.00, 2.00);
CHIMERAX_SCALE(key_noise, 0.00, 2.00);
CHIMERAX_SCALE(shank_gain, 0.00, 2.00);
// Wound-string attack experiments. The bridge drive is additive, zero
// leaves the short pressure path confined to the plain wires.
CHIMERAX_SCALE(mode_bandwidth, 1.00, 2.50);
CHIMERAX_SCALE(attack_build, 0.35, 4.00);
CHIMERAX_SCALE(wire_decay, 0.35, 2.00);
CHIMERAX_SCALE(early_gain, 0.00, 3.00);
CHIMERAX_SCALE(bass_body, 0.40, 1.60);
CHIMERAX_SCALE(bass_presence, 0.50, 2.50);
CHIMERAX_VALUE(bass_bridge_drive, 0.00, 1.50, 0.00);
CHIMERAX_VALUE(bass_bridge_mid, 0.00, 1.50, 0.00);
// Independent of the keybed and the existing action rustle.
CHIMERAX_VALUE(bass_contact_noise, 0.00, 2.00, 0.00);
// Shared across all keys.
CHIMERAX_SCALE(board_frequency, 0.80, 1.20);
CHIMERAX_SCALE(board_q, 0.50, 2.00);
CHIMERAX_SCALE(board_gain, 0.00, 2.00);
CHIMERAX_SCALE(rim_gain, 0.00, 2.00);
CHIMERAX_SCALE(bridge_frequency, 0.80, 1.20);
CHIMERAX_SCALE(bridge_q, 0.50, 2.00);
CHIMERAX_SCALE(bridge_gain, 0.00, 2.00);
CHIMERAX_SCALE(direct_gain, 0.00, 2.00);
CHIMERAX_SCALE(sympathetic_gain, 0.00, 2.00);
} // namespace voicing
#undef CHIMERAX_SCALE
#undef CHIMERAX_VALUE
} // namespace chimerax::dsp::piano_model
