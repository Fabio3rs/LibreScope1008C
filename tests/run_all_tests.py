import subprocess
import sys
import os

TESTS = [
    {
        "name": "AMR Parser Tests",
        "cmd": [
            "g++", "-std=c++23", "-Wall", "-Wextra", "-Werror", "-O2", "-static",
            "-Iinclude", "tests/test_amr_parser.cpp", "-o", "test_amr_parser.exe"
        ],
        "exe": "./test_amr_parser.exe"
    },
    {
        "name": "Simulated Device Tests",
        "cmd": [
            "g++", "-std=c++23", "-Wall", "-Wextra", "-Werror", "-O2", "-static",
            "-Iinclude", "src/backends/simulated_device.cpp", "tests/test_simulated_device.cpp", "-o", "test_simulated_device.exe"
        ],
        "exe": "./test_simulated_device.exe"
    },
    {
        "name": "Protocol & Deinterleaving Tests",
        "cmd": [
            "g++", "-std=c++23", "-Wall", "-Wextra", "-Werror", "-O2", "-static",
            "-Iinclude", "tests/test_protocol.cpp", "-o", "test_protocol.exe"
        ],
        "exe": "./test_protocol.exe"
    },
    {
        "name": "UsbDevice Mock & libusb Integration Tests",
        "cmd": [
            "g++", "-std=c++23", "-Wall", "-Wextra", "-Werror", "-O2", "-static",
            "-Iinclude", "-Ilibusb-1.0.30/include",
            "src/backends/usb_compat.cpp", "src/backends/usb_device.cpp", "tests/test_usb_device.cpp",
            "libusb-1.0.30/MinGW32/static/libusb-1.0.a",
            "-o", "test_usb_device.exe"
        ],
        "exe": "./test_usb_device.exe"
    }
]

def main():
    print("=" * 60)
    print(" HANTEK 1008C C++23 AUTOMATED TEST RUNNER")
    print("=" * 60)

    total_suites = len(TESTS)
    passed_suites = 0

    for idx, test in enumerate(TESTS, 1):
        print(f"\n[{idx}/{total_suites}] Building {test['name']}...")
        build_res = subprocess.run(test["cmd"], capture_output=True, text=True)
        if build_res.returncode != 0:
            print(f"FAILED to build {test['name']}:")
            print(build_res.stderr)
            continue

        print(f"[{idx}/{total_suites}] Running {test['name']}...")
        run_res = subprocess.run([test["exe"]], capture_output=True, text=True)
        print(run_res.stdout)
        if run_res.returncode != 0:
            print(f"FAILED execution of {test['name']} (exit code {run_res.returncode}):")
            print(run_res.stderr)
            continue

        passed_suites += 1

    print("\n" + "=" * 60)
    print(f" SUMMARY: {passed_suites} / {total_suites} test suites passed cleanly.")
    print("=" * 60)

    if passed_suites != total_suites:
        sys.exit(1)

if __name__ == "__main__":
    main()
