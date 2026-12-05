// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <pybind11/pybind11.h>

#include <dinrail/IProfilometer2DControl.h>
#include <dinrail/bindings/core/IProfilometer2DControl.h>
#include <dinrail/bindings/core/InterfaceRegistry.h>
#include <dinrail/bindings/core/MethodWrapper.h>

namespace dinrail::bindings::core
{

void CreateIProfilometer2DControl(pybind11::module_& module)
{
    namespace py = ::pybind11;
    using ::dinrail::IProfilometer2DControl;
    using ::dinrail::Profilometer2DAcquisitionState;

    py::enum_<Profilometer2DAcquisitionState>(module, "Profilometer2DAcquisitionState")
        .value("Stopped", Profilometer2DAcquisitionState::Stopped)
        .value("Acquiring", Profilometer2DAcquisitionState::Acquiring);

    py::class_<IProfilometer2DControl> control(module, "IProfilometer2DControl");
    control.def("startAcquisition", wrapMethod(&IProfilometer2DControl::startAcquisition))
        .def("stopAcquisition", wrapMethod(&IProfilometer2DControl::stopAcquisition))
        .def("getAcquisitionState", wrapMethod(&IProfilometer2DControl::getAcquisitionState));
    registerInterface(module, control);
}

} // namespace dinrail::bindings::core
