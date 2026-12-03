// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <pybind11/pybind11.h>

#include <dinrail/IProfilometer2D.h>
#include <dinrail/bindings/core/IProfilometer2D.h>
#include <dinrail/bindings/core/InterfaceRegistry.h>
#include <dinrail/bindings/core/MethodWrapper.h>

#include <cstddef>

namespace dinrail::bindings::core
{

void CreateIProfilometer2D(pybind11::module_& module)
{
    namespace py = ::pybind11;
    using ::dinrail::IProfilometer2D;
    using ::dinrail::Profilometer2DMeasurementRange;
    using ::dinrail::Profilometer2DStatus;

    py::enum_<Profilometer2DStatus>(module, "Profilometer2DStatus")
        .value("Ok", Profilometer2DStatus::Ok)
        .value("Error", Profilometer2DStatus::Error)
        .value("Overflow", Profilometer2DStatus::Overflow)
        .value("Timeout", Profilometer2DStatus::Timeout)
        .value("WaitingForFirstRead", Profilometer2DStatus::WaitingForFirstRead)
        .value("Unknown", Profilometer2DStatus::Unknown);

    py::class_<Profilometer2DMeasurementRange>(module, "Profilometer2DMeasurementRange")
        .def(py::init<>())
        .def_readwrite("zMin", &Profilometer2DMeasurementRange::zMin)
        .def_readwrite("zMax", &Profilometer2DMeasurementRange::zMax)
        .def_readwrite("xMinAtZMin", &Profilometer2DMeasurementRange::xMinAtZMin)
        .def_readwrite("xMaxAtZMin", &Profilometer2DMeasurementRange::xMaxAtZMin)
        .def_readwrite("xMinAtZMax", &Profilometer2DMeasurementRange::xMinAtZMax)
        .def_readwrite("xMaxAtZMax", &Profilometer2DMeasurementRange::xMaxAtZMax);

    // Output vectors have one element per point of the profile.
    const auto profileSize = [](IProfilometer2D& self, const auto&) -> std::size_t {
        std::size_t size = 0;
        return self.getProfileSize(size).ok() ? size : 0;
    };

    py::class_<IProfilometer2D> profilometer(module, "IProfilometer2D");
    profilometer
        .def("getProfilometer2DStatus", wrapMethod(&IProfilometer2D::getProfilometer2DStatus))
        .def("getProfilometer2DFrameName", wrapMethod(&IProfilometer2D::getProfilometer2DFrameName))
        .def("getProfileSize", wrapMethod(&IProfilometer2D::getProfileSize))
        .def("getProfileMeasurementRange", wrapMethod(&IProfilometer2D::getProfileMeasurementRange))
        .def("getProfile", wrapMethod(&IProfilometer2D::getProfile, profileSize));
    registerInterface(module, profilometer);
}

} // namespace dinrail::bindings::core
