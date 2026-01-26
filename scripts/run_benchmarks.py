#!/usr/bin/env python3
"""
Benchmark Runner for C++ vs Rust Performance Comparison

This script builds and runs all benchmarks, collecting results in JSON format.
"""

import argparse
import json
import os
import platform
import subprocess
import sys
import time
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path
from typing import Dict, List, Optional

# Project root
ROOT = Path(__file__).parent.parent

# Output directories
RESULTS_DIR = ROOT / "results"
CPP_BUILD_DIR = ROOT / "cpp" / "build"
RUST_TARGET_DIR = ROOT / "rust" / "target" / "release"

PATTERNS = ["raii", "ringbuffer", "async_io", "string_processing"]


@dataclass
class SystemInfo:
    """System information for benchmark context."""
    os_name: str = ""
    os_version: str = ""
    cpu_model: str = ""
    cpu_cores: int = 0
    memory_gb: float = 0.0
    cpp_compiler: str = ""
    cpp_version: str = ""
    rust_version: str = ""
    timestamp: str = ""

    def to_dict(self) -> dict:
        return {
            "os": {"name": self.os_name, "version": self.os_version},
            "cpu": {"model": self.cpu_model, "cores": self.cpu_cores},
            "memory_gb": self.memory_gb,
            "compilers": {
                "cpp": {"name": self.cpp_compiler, "version": self.cpp_version},
                "rust": self.rust_version,
            },
            "timestamp": self.timestamp,
        }


def get_system_info() -> SystemInfo:
    """Collect system information."""
    info = SystemInfo()
    info.os_name = platform.system()
    info.os_version = platform.version()
    info.cpu_cores = os.cpu_count() or 0
    info.timestamp = datetime.now().isoformat()

    # Get CPU model
    if info.os_name == "Linux":
        try:
            with open("/proc/cpuinfo") as f:
                for line in f:
                    if "model name" in line:
                        info.cpu_model = line.split(":")[1].strip()
                        break
        except:
            info.cpu_model = "Unknown"
    elif info.os_name == "Darwin":
        try:
            result = subprocess.run(
                ["sysctl", "-n", "machdep.cpu.brand_string"],
                capture_output=True,
                text=True,
            )
            info.cpu_model = result.stdout.strip()
        except:
            info.cpu_model = "Unknown"
    elif info.os_name == "Windows":
        try:
            result = subprocess.run(
                ["wmic", "cpu", "get", "name"],
                capture_output=True,
                text=True,
            )
            lines = result.stdout.strip().split("\n")
            if len(lines) > 1:
                info.cpu_model = lines[1].strip()
        except:
            info.cpu_model = platform.processor()

    # Get compiler versions
    try:
        result = subprocess.run(["rustc", "--version"], capture_output=True, text=True)
        info.rust_version = result.stdout.strip()
    except:
        info.rust_version = "Unknown"

    # Try to get C++ compiler version
    for compiler in ["g++", "clang++", "cl"]:
        try:
            if compiler == "cl":
                result = subprocess.run([compiler], capture_output=True, text=True)
                info.cpp_compiler = "MSVC"
                # Parse version from output
            else:
                result = subprocess.run(
                    [compiler, "--version"], capture_output=True, text=True
                )
                info.cpp_compiler = compiler
                info.cpp_version = result.stdout.split("\n")[0]
            break
        except:
            continue

    return info


def build_cpp(patterns: List[str], verbose: bool = False) -> bool:
    """Build C++ benchmarks using CMake."""
    print("Building C++ benchmarks...")

    CPP_BUILD_DIR.mkdir(parents=True, exist_ok=True)

    # Configure
    cmake_cmd = [
        "cmake",
        "-B", str(CPP_BUILD_DIR),
        "-S", str(ROOT / "cpp"),
        "-DCMAKE_BUILD_TYPE=Release",
    ]

    if verbose:
        print(f"  Running: {' '.join(cmake_cmd)}")

    result = subprocess.run(cmake_cmd, capture_output=not verbose)
    if result.returncode != 0:
        print("  CMake configure failed!")
        if not verbose:
            print(result.stderr.decode())
        return False

    # Build
    build_cmd = ["cmake", "--build", str(CPP_BUILD_DIR), "--config", "Release", "-j"]

    if verbose:
        print(f"  Running: {' '.join(build_cmd)}")

    result = subprocess.run(build_cmd, capture_output=not verbose)
    if result.returncode != 0:
        print("  Build failed!")
        if not verbose:
            print(result.stderr.decode())
        return False

    print("  C++ build complete.")
    return True


def build_rust(patterns: List[str], verbose: bool = False) -> bool:
    """Build Rust benchmarks using Cargo."""
    print("Building Rust benchmarks...")

    cargo_cmd = ["cargo", "build", "--release"]

    if verbose:
        print(f"  Running: {' '.join(cargo_cmd)}")

    result = subprocess.run(
        cargo_cmd,
        cwd=ROOT / "rust",
        capture_output=not verbose,
    )

    if result.returncode != 0:
        print("  Cargo build failed!")
        if not verbose:
            print(result.stderr.decode())
        return False

    print("  Rust build complete.")
    return True


def run_cpp_benchmark(pattern: str, output_dir: Path, verbose: bool = False) -> Optional[Path]:
    """Run a C++ benchmark and save results."""
    bench_name = f"bench_{pattern}"

    # Find executable
    if platform.system() == "Windows":
        exe_path = CPP_BUILD_DIR / pattern / "Release" / f"{bench_name}.exe"
        if not exe_path.exists():
            exe_path = CPP_BUILD_DIR / pattern / f"{bench_name}.exe"
    else:
        exe_path = CPP_BUILD_DIR / pattern / bench_name

    if not exe_path.exists():
        print(f"  C++ benchmark not found: {exe_path}")
        return None

    output_file = output_dir / f"cpp_{pattern}.json"

    cmd = [
        str(exe_path),
        f"--benchmark_format=json",
        f"--benchmark_out={output_file}",
    ]

    if verbose:
        print(f"  Running: {' '.join(cmd)}")

    result = subprocess.run(cmd, capture_output=True, text=True)

    if result.returncode != 0:
        print(f"  C++ benchmark failed: {pattern}")
        if verbose:
            print(result.stderr)
        return None

    return output_file


def run_rust_benchmark(pattern: str, output_dir: Path, verbose: bool = False) -> Optional[Path]:
    """Run a Rust benchmark and save results."""
    output_file = output_dir / f"rust_{pattern}.json"

    # Run criterion benchmark
    cmd = [
        "cargo", "bench",
        "--package", pattern,
        "--", "--noplot",
    ]

    if verbose:
        print(f"  Running: {' '.join(cmd)}")

    result = subprocess.run(
        cmd,
        cwd=ROOT / "rust",
        capture_output=True,
        text=True,
    )

    # Criterion outputs to target/criterion
    criterion_dir = ROOT / "rust" / "target" / "criterion"

    # Try to collect criterion JSON results
    if criterion_dir.exists():
        # Copy criterion results to our output directory
        benchmark_json = {
            "pattern": pattern,
            "language": "rust",
            "benchmarks": [],
        }

        for bench_dir in criterion_dir.iterdir():
            if bench_dir.is_dir():
                estimates_file = bench_dir / "new" / "estimates.json"
                if estimates_file.exists():
                    with open(estimates_file) as f:
                        estimates = json.load(f)
                        benchmark_json["benchmarks"].append({
                            "name": bench_dir.name,
                            "estimates": estimates,
                        })

        with open(output_file, "w") as f:
            json.dump(benchmark_json, f, indent=2)

        return output_file

    # Fallback: parse text output
    benchmark_json = {
        "pattern": pattern,
        "language": "rust",
        "raw_output": result.stdout,
    }

    with open(output_file, "w") as f:
        json.dump(benchmark_json, f, indent=2)

    return output_file


def run_benchmarks(
    patterns: List[str],
    languages: List[str],
    verbose: bool = False,
) -> Dict[str, Path]:
    """Run all benchmarks and return paths to result files."""
    results = {}

    # Create output directory
    timestamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    output_dir = RESULTS_DIR / timestamp
    output_dir.mkdir(parents=True, exist_ok=True)

    # Save system info
    system_info = get_system_info()
    with open(output_dir / "system_info.json", "w") as f:
        json.dump(system_info.to_dict(), f, indent=2)

    for pattern in patterns:
        print(f"\nRunning benchmarks for: {pattern}")

        if "cpp" in languages:
            print("  Running C++ benchmark...")
            result = run_cpp_benchmark(pattern, output_dir, verbose)
            if result:
                results[f"cpp_{pattern}"] = result
                print(f"    Saved to: {result}")

        if "rust" in languages:
            print("  Running Rust benchmark...")
            result = run_rust_benchmark(pattern, output_dir, verbose)
            if result:
                results[f"rust_{pattern}"] = result
                print(f"    Saved to: {result}")

    return results


def main():
    parser = argparse.ArgumentParser(
        description="Run C++ and Rust performance comparison benchmarks"
    )
    parser.add_argument(
        "--pattern",
        "-p",
        choices=PATTERNS + ["all"],
        default="all",
        help="Pattern to benchmark (default: all)",
    )
    parser.add_argument(
        "--language",
        "-l",
        choices=["cpp", "rust", "both"],
        default="both",
        help="Language to benchmark (default: both)",
    )
    parser.add_argument(
        "--build-only",
        action="store_true",
        help="Only build, don't run benchmarks",
    )
    parser.add_argument(
        "--skip-build",
        action="store_true",
        help="Skip building, only run benchmarks",
    )
    parser.add_argument(
        "--verbose",
        "-v",
        action="store_true",
        help="Verbose output",
    )
    parser.add_argument(
        "--all",
        "-a",
        action="store_true",
        help="Run all benchmarks",
    )

    args = parser.parse_args()

    # Determine patterns to run
    patterns = PATTERNS if args.pattern == "all" or args.all else [args.pattern]

    # Determine languages
    if args.language == "both":
        languages = ["cpp", "rust"]
    else:
        languages = [args.language]

    print("=" * 60)
    print("C++ vs Rust Performance Comparison Suite")
    print("=" * 60)
    print(f"Patterns: {', '.join(patterns)}")
    print(f"Languages: {', '.join(languages)}")
    print()

    # Build
    if not args.skip_build:
        if "cpp" in languages:
            if not build_cpp(patterns, args.verbose):
                print("C++ build failed!")
                sys.exit(1)

        if "rust" in languages:
            if not build_rust(patterns, args.verbose):
                print("Rust build failed!")
                sys.exit(1)

    if args.build_only:
        print("\nBuild complete. Skipping benchmark execution.")
        return

    # Run benchmarks
    results = run_benchmarks(patterns, languages, args.verbose)

    print("\n" + "=" * 60)
    print("Benchmark Results")
    print("=" * 60)

    for name, path in results.items():
        print(f"  {name}: {path}")

    print(f"\nResults saved to: {RESULTS_DIR}")
    print("\nRun 'python scripts/generate_report.py' to generate comparison report.")


if __name__ == "__main__":
    main()
