// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <pybind11/pybind11.h>

#include <dinrail/bindings/core/Module.h>

// Create the Python module
PYBIND11_MODULE(bindings, m)
{
    m.doc() = "dinrail bindings";

    // Vector outputs are numpy arrays, so fail at import time rather than at the first call.
    try
    {
        pybind11::module_::import("numpy");
    } catch (const pybind11::error_already_set&)
    {
        throw pybind11::import_error("dinrail requires numpy, but it could not be imported. "
                                     "Install it with your favorite package manager.");
    }

    dinrail::bindings::core::CreateModule(m);
}
