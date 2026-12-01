#pragma once

#include <compare>
#include <limits>
#include <stdexcept>

namespace wb::model {

template <class Dimension> class Unit {
  public:
    consteval explicit Unit(double scale, double offset = 0.0) : scale_(scale), offset_(offset) {
        constexpr double max = std::numeric_limits<double>::max();
        if (!(scale > 0.0 && scale <= max && offset >= -max && offset <= max)) {
            throw std::invalid_argument("A unit needs a positive finite scale and finite offset");
        }
    }

    [[nodiscard]] constexpr double to_si(double value) const {
        return value * scale_ + offset_;
    }
    [[nodiscard]] constexpr double from_si(double value) const {
        return (value - offset_) / scale_;
    }

  private:
    double scale_;
    double offset_;
};

template <class Dimension> class Quantity {
  public:
    constexpr Quantity() = default;

    [[nodiscard]] static constexpr Quantity from_si(double value) {
        return Quantity(value);
    }
    [[nodiscard]] static constexpr Quantity from(double value, Unit<Dimension> unit) {
        return from_si(unit.to_si(value));
    }
    [[nodiscard]] constexpr double si_value() const {
        return si_value_;
    }
    [[nodiscard]] constexpr double in(Unit<Dimension> unit) const {
        return unit.from_si(si_value_);
    }

    auto operator<=>(const Quantity&) const = default;

    friend constexpr Quantity operator+(Quantity a, Quantity b) {
        return from_si(a.si_value_ + b.si_value_);
    }
    friend constexpr Quantity operator-(Quantity a, Quantity b) {
        return from_si(a.si_value_ - b.si_value_);
    }
    friend constexpr Quantity operator*(Quantity quantity, double scalar) {
        return from_si(quantity.si_value_ * scalar);
    }
    friend constexpr Quantity operator*(double scalar, Quantity quantity) {
        return quantity * scalar;
    }
    friend constexpr Quantity operator/(Quantity quantity, double scalar) {
        return from_si(quantity.si_value_ / scalar);
    }
    friend constexpr double operator/(Quantity a, Quantity b) {
        return a.si_value_ / b.si_value_;
    }

  private:
    explicit constexpr Quantity(double value) : si_value_(value) {}
    double si_value_{};
};

namespace dimension {
struct Mass;
struct Length;
struct Time;
struct Volume;
struct Density;
struct Viscosity;
struct Diffusivity;
struct Pressure;
struct Temperature;
struct Force;
struct InverseLength;
} // namespace dimension

using Mass = Quantity<dimension::Mass>;
using Length = Quantity<dimension::Length>;
using Time = Quantity<dimension::Time>;
using Volume = Quantity<dimension::Volume>;
using Density = Quantity<dimension::Density>;
using Viscosity = Quantity<dimension::Viscosity>;
using Diffusivity = Quantity<dimension::Diffusivity>;
using Pressure = Quantity<dimension::Pressure>;
using Temperature = Quantity<dimension::Temperature>;
using Force = Quantity<dimension::Force>;
using InverseLength = Quantity<dimension::InverseLength>;

namespace units {
inline constexpr Unit<dimension::Mass> kilograms{1.0}, grams{1e-3};
inline constexpr Unit<dimension::Length> metres{1.0}, millimetres{1e-3};
inline constexpr Unit<dimension::Time> seconds{1.0}, milliseconds{1e-3};
inline constexpr Unit<dimension::Volume> cubic_metres{1.0}, litres{1e-3};
inline constexpr Unit<dimension::Density> kilograms_per_cubic_metre{1.0};
inline constexpr Unit<dimension::Density> grams_per_cubic_centimetre{1e3};
inline constexpr Unit<dimension::Viscosity> pascal_seconds{1.0}, millipascal_seconds{1e-3};
inline constexpr Unit<dimension::Diffusivity> square_metres_per_second{1.0};
inline constexpr Unit<dimension::Diffusivity> square_millimetres_per_second{1e-6};
inline constexpr Unit<dimension::Pressure> pascals{1.0}, megapascals{1e6};
inline constexpr Unit<dimension::Temperature> kelvin{1.0}, degrees_celsius{1.0, 273.15};
inline constexpr Unit<dimension::Force> newtons{1.0};
inline constexpr Unit<dimension::InverseLength> reciprocal_metres{1.0};
} // namespace units

} // namespace wb::model
