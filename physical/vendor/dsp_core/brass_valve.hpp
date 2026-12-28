#pragma once
#include "brass_impedance.hpp"
#include "zdf_svf.hpp"

namespace chimerax::dsp {

// Reduced mechanical lip model. Pressures, gap and volume flow are normalized.
// A relatively lightly damped opening motion drives the valve. A smaller,
// faster motion models deformation of the lip edge. Both respond to the
// pressure difference across the lips, without a periodic forcing signal.
template<class Tube>
struct BrassValve {
    Tube tube;
    ZdfSvf edge;
    double displacement{}, speedState{}, g{}, loss{};
    double aperture{}, contact{}, velocity{};
    double pressureDrop{}, pressure{}, jetFlow{}, sweptFlow{}, flow{};
    double jetState{}, resistiveDrop{};
    double absorbedFlow{};

    static constexpr double contactStiffness = .30;
    static constexpr double edgeRatio = 1.69;
    static constexpr double edgeWeight = .023;

    void tuneLip(double hz, double q, double rate) noexcept {
        g = std::tan(kPi * hz / rate);
        loss = 1. / q;
        edge.setParams(edgeRatio * hz, 2.1, rate);
    }

    // Balance the static spring and the compressed tissue before the first
    // release. Starting at zero displacement would create an artificial pulse.
    void setRestPosition(double bias) noexcept {
        displacement = -contactStiffness * std::min(0., bias) / (1. + contactStiffness);
    }

    struct Drive {
        double mouth, bias, conductance, contactWidth, squeeze, otherFlow, sqrtInertance;
        double sealAdmittance;
    };

    void step(const Drive& d) noexcept {
        // Evaluate geometry at the start of this step. A rounded sealing
        // edge has a continuously differentiable open area at both limits.
        const double gap = displacement + edgeWeight * edge.s2 + d.bias;
        const double open = std::clamp(.5 + .5 * gap / d.contactWidth, 0., 1.);
        contact = 1. - open;
        aperture = gap >= d.contactWidth ? gap : d.contactWidth * open * open;
        const double jet = d.conductance * std::min(aperture, 2.);

        // A moving lip displaces air even before a through-jet can form.
        // Approximate the extra area swept near contact with a smooth patch.
        const double depth = std::clamp(gap / .27, -1., 1.);
        const double patch = 1. - depth * depth;
        const double sweep = .001 + d.squeeze * patch * patch;

        // Mid-step velocity in units of displacement per radian of the free
        // lip resonance. With geometry frozen, both velocities are affine in
        // this sample's pressure drop. Include the loading in the flow solve.
        const double damping = loss + .17 * contact;
        const double restoring = displacement + contactStiffness * std::min(0., gap);
        const double inverse = 1. / (1. + g * (damping + g));
        const double a = (speedState - g * restoring) * inverse;
        const double b = g * inverse;
        const double edgeSpeed = edge.a1 * edge.s1 - edge.a2 * edge.s2;
        constexpr double edgeScale = edgeWeight * edgeRatio;
        // A tongue seal adds a dissipative load at the mouthpiece. Solve
        // p = history + Z (sourceFlow - Y p) implicitly. The power leaving
        // the bore here is Y p^2, nonnegative at every opening.
        const double loading = 1. / (1. + d.sealAdmittance * tube.direct);
        const double impedance = tube.direct * loading;
        const double history = tube.history() * loading;
        const double known = d.otherFlow + sweep * (a + edgeScale * edgeSpeed);
        const double head = d.mouth - history - impedance * known;

        // Signed Bernoulli jet u = jet*r in series with air inertance.
        // With j = sqrt(L/dt)*u, the drop is r|r| + sqrt(L/dt)*(j-j_old).
        // Holding j across a change of register preserves the stored j^2/2.
        // The implicit step dissipates (j-j_old)^2/2, even at full closure.
        const double quadratic = 1. + impedance * sweep * (b + edgeScale * edge.a2);
        const double linear = (impedance + quadratic * d.sqrtInertance * d.sqrtInertance) * jet;
        const double drive = head + quadratic * d.sqrtInertance * jetState;
        const double denom = std::sqrt(4. * quadratic * std::abs(drive) + linear * linear) + linear;
        const double r = denom > 0. ? 2. * drive / denom : 0.;
        jetFlow = jet * r;
        jetState = flushDenormal(d.sqrtInertance * jetFlow);
        resistiveDrop = r * std::abs(r);
        pressureDrop = (head - impedance * jetFlow) / quadratic;
        velocity = a + b * pressureDrop;
        speedState = flushDenormal(2. * velocity - speedState);
        displacement = flushDenormal(displacement + 2. * g * velocity);
        const auto deformation = edge.processAll(pressureDrop);
        sweptFlow = sweep * (velocity + edgeScale * deformation.bp);
        const double sourceFlow = jetFlow + sweptFlow + d.otherFlow;
        pressure = history + impedance * sourceFlow;
        absorbedFlow = d.sealAdmittance * pressure;
        flow = sourceFlow - absorbedFlow;
        tube.push(flow);
    }
};

} // namespace chimerax::dsp
