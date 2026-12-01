#pragma once
#include <wb/model/identity.hpp>
#include <wb/model/units.hpp>

#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>

namespace wb::model {
enum class PropertyOrigin { assigned, measured };
enum class MaterialState { liquid, solid };

template <class QuantityType> struct MaterialProperty {
    QuantityType value;
    PropertyOrigin origin;
    MaterialState state;
    Temperature temperature;
    std::string source;
    std::optional<QuantityType> standard_uncertainty;
    void validate() const {
        if (!std::isfinite(value.si_value()) || !std::isfinite(temperature.si_value()) ||
            temperature.si_value() <= 0 || source.empty())
            throw std::invalid_argument(
                "Material property needs a finite value, absolute temperature and source");
        if (standard_uncertainty && (!std::isfinite(standard_uncertainty->si_value()) ||
                                     standard_uncertainty->si_value() < 0))
            throw std::invalid_argument("Invalid property uncertainty");
    }
    bool operator==(const MaterialProperty&) const = default;
};

struct MaterialRevision {
    MaterialRevisionId id;
    std::string name;
    MaterialProperty<Density> density;
    MaterialProperty<Viscosity> viscosity;
    MaterialProperty<Diffusivity> diffusivity;
    MaterialProperty<Pressure> young_modulus;
    MaterialProperty<InverseLength> absorption;
    double poisson_ratio;
    void validate() const {
        density.validate();
        viscosity.validate();
        diffusivity.validate();
        young_modulus.validate();
        absorption.validate();
        if (name.empty() || density.value.si_value() <= 0 || viscosity.value.si_value() <= 0 ||
            diffusivity.value.si_value() < 0 || young_modulus.value.si_value() <= 0 ||
            absorption.value.si_value() < 0 || !(poisson_ratio > -1 && poisson_ratio < 0.5))
            throw std::invalid_argument("Material revision contains an invalid physical property");
        if (viscosity.state != MaterialState::liquid ||
            diffusivity.state != MaterialState::liquid ||
            young_modulus.state != MaterialState::solid)
            throw std::invalid_argument(
                "Material property phase is incompatible with its experiment");
    }
    bool operator==(const MaterialRevision&) const = default;
};

// Reference values for the fictional optical casting media. The elastic test uses a separately
// assigned solid phase. Tagging a medium changes its optical absorption only.
inline MaterialRevision optical_medium(bool tagged) {
    const auto temperature = Temperature::from_si(293.15);
    auto property = [&]<class T>(T value, MaterialState state) {
        return MaterialProperty<T>{value,       PropertyOrigin::assigned,       state,
                                   temperature, "Optical reference fixture v1", std::nullopt};
    };
    const auto liquid = MaterialState::liquid, solid = MaterialState::solid;
    return {MaterialRevisionId{tagged ? "optical-tag-v1" : "optical-clear-v1"},
            tagged ? "Tagged optical medium" : "Clear optical medium",
            property(Density::from_si(1000), liquid),
            property(Viscosity::from_si(0.012), liquid),
            property(Diffusivity::from_si(0.001), liquid),
            property(Pressure::from_si(1e7), solid),
            property(InverseLength::from_si(tagged ? 40.0 : 10.0), solid),
            0.3};
}
} // namespace wb::model
