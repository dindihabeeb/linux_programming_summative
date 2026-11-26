"""Build script for the sensor_processor C extension.

    python3 setup.py build_ext --inplace

produces sensor_processor.cpython-<version>-<platform>.so next to this
file, so `import sensor_processor` works from this folder.
"""
from setuptools import Extension, setup

module = Extension(
    "sensor_processor",
    sources=["src/module.c", "src/convert.c", "src/calc.c"],
    include_dirs=["src"],
    # -ffp-contract=off: no fused multiply-add, so the compensated sum
    # gets the exact roundings it relies on.
    # -fvisibility=hidden: only PyInit_sensor_processor is exported.
    extra_compile_args=["-O2", "-Wall", "-Wextra", "-Werror",
                        "-ffp-contract=off", "-fvisibility=hidden"],
)

setup(name="sensor_processor",
      version="1.0",
      description="Native C filtering and analysis of IoT sensor readings",
      ext_modules=[module])
