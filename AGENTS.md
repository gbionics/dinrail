# Repository guidelines

Follow the [project conventions and guidelines](docs/conventions-and-guidelines.md)
when editing this repository.

## Verification

Always run the test suite through Pixi with `pixi run test`. This task configures,
builds, and installs the project before running CTest. Use `pixi run format-check`
to check C++ formatting and `pixi run format` to apply it.

## README examples

Keep the C++ and Python Basic API examples in `README.md` in sync. Both should
configure the same device, make the same interface calls, and show the same
results using each language's API. Whenever you change either snippet, update the
matching [C++ test](src/devices/fake/dr_controlboard_fake/test/FakeMotionControlInterfacesTest.cpp)
and [Python test](bindings/python/core/tests/test_interfaces.py).
