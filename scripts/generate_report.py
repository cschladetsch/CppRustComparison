#!/usr/bin/env python3
"""
Report Generator for C++ vs Rust Performance Comparison

Generates markdown comparison tables and analysis from benchmark results.
"""

import argparse
import json
import os
import re
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path
from typing import Dict, List, Optional, Tuple

ROOT = Path(__file__).parent.parent
RESULTS_DIR = ROOT / "results"

PATTERNS = ["raii", "ringbuffer", "async_io", "string_processing"]


@dataclass
class BenchmarkResult:
    """A single benchmark result."""
    name: str
    mean_ns: float
    stddev_ns: float = 0.0
    min_ns: float = 0.0
    max_ns: float = 0.0
    iterations: int = 0
    items_per_sec: float = 0.0
    bytes_per_sec: float = 0.0


def parse_google_benchmark_json(path: Path) -> List[BenchmarkResult]:
    """Parse Google Benchmark JSON output."""
    results = []

    try:
        with open(path) as f:
            data = json.load(f)
    except (json.JSONDecodeError, FileNotFoundError):
        return results

    benchmarks = data.get("benchmarks", [])

    for bench in benchmarks:
        name = bench.get("name", "Unknown")
        # Skip aggregate entries
        if "_mean" in name or "_median" in name or "_stddev" in name:
            continue

        result = BenchmarkResult(
            name=name,
            mean_ns=bench.get("real_time", 0.0),
            iterations=bench.get("iterations", 0),
            items_per_sec=bench.get("items_per_second", 0.0),
            bytes_per_sec=bench.get("bytes_per_second", 0.0),
        )
        results.append(result)

    return results


def parse_criterion_json(path: Path) -> List[BenchmarkResult]:
    """Parse Criterion benchmark results."""
    results = []

    try:
        with open(path) as f:
            data = json.load(f)
    except (json.JSONDecodeError, FileNotFoundError):
        return results

    benchmarks = data.get("benchmarks", [])

    for bench in benchmarks:
        name = bench.get("name", "Unknown")
        estimates = bench.get("estimates", {})

        mean = estimates.get("mean", {})
        mean_ns = mean.get("point_estimate", 0.0)

        result = BenchmarkResult(
            name=name,
            mean_ns=mean_ns,
        )
        results.append(result)

    return results


def format_time(ns: float) -> str:
    """Format time in appropriate units."""
    if ns < 1000:
        return f"{ns:.2f} ns"
    elif ns < 1_000_000:
        return f"{ns / 1000:.2f} µs"
    elif ns < 1_000_000_000:
        return f"{ns / 1_000_000:.2f} ms"
    else:
        return f"{ns / 1_000_000_000:.2f} s"


def format_throughput(per_sec: float) -> str:
    """Format throughput in appropriate units."""
    if per_sec < 1000:
        return f"{per_sec:.2f} /s"
    elif per_sec < 1_000_000:
        return f"{per_sec / 1000:.2f} K/s"
    elif per_sec < 1_000_000_000:
        return f"{per_sec / 1_000_000:.2f} M/s"
    else:
        return f"{per_sec / 1_000_000_000:.2f} G/s"


def calculate_winner(cpp_time: float, rust_time: float) -> Tuple[str, float]:
    """Calculate which language is faster and by how much."""
    if cpp_time == 0 or rust_time == 0:
        return "N/A", 0.0

    if cpp_time < rust_time:
        ratio = rust_time / cpp_time
        return "C++", ratio
    else:
        ratio = cpp_time / rust_time
        return "Rust", ratio


def generate_comparison_table(
    cpp_results: List[BenchmarkResult],
    rust_results: List[BenchmarkResult],
    pattern: str,
) -> str:
    """Generate a markdown comparison table."""
    lines = [
        f"## {pattern.replace('_', ' ').title()}",
        "",
        "| Benchmark | C++ | Rust | Winner | Ratio |",
        "|-----------|-----|------|--------|-------|",
    ]

    # Match benchmarks by name (fuzzy matching)
    cpp_dict = {r.name: r for r in cpp_results}
    rust_dict = {r.name: r for r in rust_results}

    all_names = set(cpp_dict.keys()) | set(rust_dict.keys())

    for name in sorted(all_names):
        cpp_result = cpp_dict.get(name)
        rust_result = rust_dict.get(name)

        cpp_time = format_time(cpp_result.mean_ns) if cpp_result else "N/A"
        rust_time = format_time(rust_result.mean_ns) if rust_result else "N/A"

        if cpp_result and rust_result:
            winner, ratio = calculate_winner(cpp_result.mean_ns, rust_result.mean_ns)
            ratio_str = f"{ratio:.2f}x" if ratio > 1 else "~1x"
            winner_str = f"**{winner}**" if ratio > 1.1 else "Tie"
        else:
            winner_str = "N/A"
            ratio_str = "N/A"

        # Truncate long names
        display_name = name if len(name) <= 40 else name[:37] + "..."

        lines.append(f"| {display_name} | {cpp_time} | {rust_time} | {winner_str} | {ratio_str} |")

    lines.append("")
    return "\n".join(lines)


def generate_summary(results: Dict[str, Dict[str, List[BenchmarkResult]]]) -> str:
    """Generate an overall summary."""
    lines = [
        "## Summary",
        "",
    ]

    cpp_wins = 0
    rust_wins = 0
    ties = 0
    total = 0

    for pattern, lang_results in results.items():
        cpp_results = lang_results.get("cpp", [])
        rust_results = lang_results.get("rust", [])

        cpp_dict = {r.name: r for r in cpp_results}
        rust_dict = {r.name: r for r in rust_results}

        for name in set(cpp_dict.keys()) & set(rust_dict.keys()):
            cpp_time = cpp_dict[name].mean_ns
            rust_time = rust_dict[name].mean_ns

            if cpp_time > 0 and rust_time > 0:
                total += 1
                winner, ratio = calculate_winner(cpp_time, rust_time)

                if ratio < 1.05:  # Within 5% is a tie
                    ties += 1
                elif winner == "C++":
                    cpp_wins += 1
                else:
                    rust_wins += 1

    if total > 0:
        lines.extend([
            f"| Metric | Count | Percentage |",
            f"|--------|-------|------------|",
            f"| C++ Faster | {cpp_wins} | {cpp_wins/total*100:.1f}% |",
            f"| Rust Faster | {rust_wins} | {rust_wins/total*100:.1f}% |",
            f"| Tie (within 5%) | {ties} | {ties/total*100:.1f}% |",
            f"| **Total Benchmarks** | {total} | 100% |",
            "",
        ])
    else:
        lines.append("No comparable benchmarks found.\n")

    return "\n".join(lines)


def generate_insights() -> str:
    """Generate insights section."""
    return """## Key Insights

### Where C++ Excels
- **SSO (Small String Optimization)**: C++ std::string's SSO is highly optimized
- **Inline assembly/intrinsics**: Direct hardware access when needed
- **Mature optimizer**: Decades of optimization work in compilers

### Where Rust Excels
- **Zero-cost abstractions**: Iterator chains often optimize to tight loops
- **Borrow checker**: Enables aggressive optimizations without runtime checks
- **Modern LLVM**: Benefits from latest LLVM optimizations

### Where They're Equal
- **Lock-free atomics**: Both use the same CPU instructions
- **Memory allocation**: Both use efficient allocators
- **I/O operations**: Bound by OS/hardware limits

### Caveats
- Microbenchmarks don't reflect real-world performance
- Compiler flags significantly affect results
- Results vary by hardware and OS
- Idiomatic code may not be the fastest code

"""


def generate_methodology() -> str:
    """Generate methodology section."""
    return """## Methodology

### Measurement Approach
1. **Warm-up**: All benchmarks include warm-up iterations
2. **Multiple samples**: Statistical aggregation of many runs
3. **Same hardware**: All tests on identical hardware
4. **Release builds**: Full optimizations enabled

### Compiler Settings
- **C++**: `-O3 -march=native` (GCC/Clang) or `/O2` (MSVC)
- **Rust**: `--release` with LTO enabled

### Fairness Considerations
- Each implementation is idiomatic for its language
- No artificial handicaps or advantages
- Same algorithms where possible

"""


def find_latest_results() -> Optional[Path]:
    """Find the most recent results directory."""
    if not RESULTS_DIR.exists():
        return None

    dirs = [d for d in RESULTS_DIR.iterdir() if d.is_dir()]
    if not dirs:
        return None

    # Sort by name (timestamp format)
    dirs.sort(reverse=True)
    return dirs[0]


def load_results(results_dir: Path) -> Dict[str, Dict[str, List[BenchmarkResult]]]:
    """Load all benchmark results from a directory."""
    results = {}

    for pattern in PATTERNS:
        results[pattern] = {}

        cpp_file = results_dir / f"cpp_{pattern}.json"
        if cpp_file.exists():
            results[pattern]["cpp"] = parse_google_benchmark_json(cpp_file)

        rust_file = results_dir / f"rust_{pattern}.json"
        if rust_file.exists():
            results[pattern]["rust"] = parse_criterion_json(rust_file)

    return results


def generate_report(results_dir: Path, output_path: Path) -> None:
    """Generate the full comparison report."""
    results = load_results(results_dir)

    # Load system info
    system_info_path = results_dir / "system_info.json"
    system_info = {}
    if system_info_path.exists():
        with open(system_info_path) as f:
            system_info = json.load(f)

    lines = [
        "# C++ vs Rust Performance Comparison Report",
        "",
        f"Generated: {datetime.now().strftime('%Y-%m-%d %H:%M:%S')}",
        "",
    ]

    # System info
    if system_info:
        lines.extend([
            "## System Information",
            "",
            f"- **OS**: {system_info.get('os', {}).get('name', 'Unknown')}",
            f"- **CPU**: {system_info.get('cpu', {}).get('model', 'Unknown')}",
            f"- **Cores**: {system_info.get('cpu', {}).get('cores', 'Unknown')}",
            f"- **C++ Compiler**: {system_info.get('compilers', {}).get('cpp', {}).get('version', 'Unknown')}",
            f"- **Rust**: {system_info.get('compilers', {}).get('rust', 'Unknown')}",
            "",
        ])

    # Summary
    lines.append(generate_summary(results))

    # Comparison tables for each pattern
    for pattern in PATTERNS:
        cpp_results = results.get(pattern, {}).get("cpp", [])
        rust_results = results.get(pattern, {}).get("rust", [])

        if cpp_results or rust_results:
            lines.append(generate_comparison_table(cpp_results, rust_results, pattern))

    # Insights
    lines.append(generate_insights())

    # Methodology
    lines.append(generate_methodology())

    # Write report
    with open(output_path, "w") as f:
        f.write("\n".join(lines))

    print(f"Report generated: {output_path}")


def main():
    parser = argparse.ArgumentParser(
        description="Generate comparison report from benchmark results"
    )
    parser.add_argument(
        "--results-dir",
        "-r",
        type=Path,
        help="Results directory (default: latest)",
    )
    parser.add_argument(
        "--output",
        "-o",
        type=Path,
        default=ROOT / "BENCHMARK_REPORT.md",
        help="Output file path",
    )

    args = parser.parse_args()

    # Find results directory
    if args.results_dir:
        results_dir = args.results_dir
    else:
        results_dir = find_latest_results()

    if not results_dir or not results_dir.exists():
        print("No results found. Run benchmarks first:")
        print("  python scripts/run_benchmarks.py --all")
        return 1

    print(f"Using results from: {results_dir}")

    generate_report(results_dir, args.output)

    return 0


if __name__ == "__main__":
    exit(main())
