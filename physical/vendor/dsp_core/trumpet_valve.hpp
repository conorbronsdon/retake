#pragma once
#include "brass_valve.hpp"
#include "trumpet_impedance.hpp"

namespace chimerax::dsp {
using TrumpetValve = BrassValve<TrumpetImpedance>;
} // namespace chimerax::dsp
