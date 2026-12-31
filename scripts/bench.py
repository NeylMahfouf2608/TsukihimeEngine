import argparse
import datetime
import pathlib
import subprocess
import sys
import xml.etree.ElementTree as ET


def get_git_hash():
    try:
        out = subprocess.check_output(
            ["git", "rev-parse", "--short", "HEAD"],
            stderr=subprocess.DEVNULL,
            text=True,
        ).strip()
        if subprocess.call(["git", "diff", "--quiet"], stderr=subprocess.DEVNULL) != 0:
            out += "-dirty"
        return out
    except Exception:
        return "nogit"


def format_ns(ns):
    for unit, scale in (("s", 1e9), ("ms", 1e6), ("us", 1e3)):
        if ns >= scale:
            return f"{ns / scale:.3f} {unit}"
    return f"{ns:.2f} ns"


def parse_xml(path):
    tree = ET.parse(path)
    results = {}
    for bench in tree.findall(".//BenchmarkResults"):
        mean = bench.find("mean")
        if mean is not None:
            results[bench.attrib["name"]] = float(mean.attrib["value"])
    return results


def print_comparison(base_path, curr_path):
    base = parse_xml(base_path)
    curr = parse_xml(curr_path)

    print(f"\nCompare: {base_path.name} -> {curr_path.name}")
    print("-" * 102)
    print(f"{'Benchmark':<52} {'Before':>12} {'After':>12} {'Delta':>10} {'Speedup':>10}")
    print("-" * 102)

    for name, curr_mean in curr.items():
        short_name = name if len(name) <= 50 else name[:47] + "..."
        if name not in base:
            print(f"{short_name:<52} {'(new)':>12} {format_ns(curr_mean):>12}")
            continue

        base_mean = base[name]
        delta_pct = (curr_mean - base_mean) / base_mean * 100
        speedup = base_mean / curr_mean

        print(
            f"{short_name:<52} "
            f"{format_ns(base_mean):>12} "
            f"{format_ns(curr_mean):>12} "
            f"{delta_pct:+9.1f}% "
            f"{speedup:>9.2f}x"
        )
    print("-" * 102)


def main():
    parser = argparse.ArgumentParser(description="Run and compare Ciel.exe benchmarks")
    sub = parser.add_subparsers(dest="cmd", required=True)

    run_p = sub.add_parser("run", help="Run Ciel, save XML and compare to previous run")
    run_p.add_argument("--exe", type=pathlib.Path, required=True, help="Path to Ciel.exe")
    run_p.add_argument("--out-dir", type=pathlib.Path, default=pathlib.Path("benchmarks"))
    run_p.add_argument("--tag", default="", help="Optional label")
    run_p.add_argument("--filter", default="[Benchmark]", help="Catch2 filter")
    run_p.add_argument("--baseline", type=pathlib.Path, help="Reference XML file")

    cmp_p = sub.add_parser("compare", help="Compare two XML files")
    cmp_p.add_argument("before", type=pathlib.Path)
    cmp_p.add_argument("after", type=pathlib.Path)

    args = parser.parse_args()

    if args.cmd == "compare":
        print_comparison(args.before, args.after)
        return

    args.out_dir.mkdir(parents=True, exist_ok=True)
    previous_runs = sorted(args.out_dir.glob("*.xml"))

    timestamp = datetime.datetime.now().strftime("%Y-%m-%d_%H%M%S")
    tag = f"_{args.tag}" if args.tag else ""
    out_file = args.out_dir / f"{timestamp}_{get_git_hash()}{tag}.xml"

    cmd = [
        str(args.exe),
        args.filter,
        "--reporter", "console",
        "--reporter", f"xml::out={out_file}",
    ]
    rc = subprocess.call(cmd)
    if rc != 0:
        print(f"[bench] Ciel.exe exited with code {rc}", file=sys.stderr)
        sys.exit(rc)

    print(f"\n[bench] Saved to: {out_file}")

    baseline = args.baseline or (previous_runs[-1] if previous_runs else None)
    if baseline and baseline.exists():
        print_comparison(baseline, out_file)


if __name__ == "__main__":
    main()