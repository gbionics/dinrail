# Adding Python interfaces

Bind plugin interfaces in a separate Python module. Use `wrapMethod()` to follow the Python output convention and `registerInterface()` to make the class available to `Device.view()`.

Python methods return C++ output parameters first, followed by the success flag (`bool` or `Status`). Outputs are `None` if the call fails.

~~~cpp
#include <dinrail/bindings/core/InterfaceRegistry.h>
#include <dinrail/bindings/core/MethodWrapper.h>

using namespace dinrail::bindings::core;

PYBIND11_MODULE(my_plugin_bindings, m)
{
    pybind11::class_<IMyInterface> iface(m, "IMyInterface");
    // bool getValue(int index, double* value) -> getValue(index) -> (value, ok)
    iface.def("getValue", wrapMethod(&IMyInterface::getValue));
    registerInterface(iface);
}
~~~

~~~python
import dinrail
import my_plugin_bindings  # registers IMyInterface

device = dinrail.Device()
device.open({"device": "my_device"})
iface = device.view(my_plugin_bindings.IMyInterface)
~~~

* `Device.view()` raises `TypeError` if the interface was never registered (module not imported), and returns `None` if the device does not implement it.
* Input vectors are Python lists (or any sequence of numbers). Output vectors (`VectorProxy<double>::Ref`) are returned as `numpy.ndarray` of `float64`, so NumPy must be installed at runtime. These methods need a size function as second argument of `wrapMethod()`, e.g. `constantOutputSize(3)`.
* A returned interface keeps its `Device` alive, but it is invalidated by `Device.close()`.
* The module must link `dinrail::dinrail` and be built with the same pybind11 ABI as the dinrail bindings.
