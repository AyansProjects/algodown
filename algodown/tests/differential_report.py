"""Write docs/examples/flagship/differential.json: how far the flagship programs differ between targets.

    python3 algodown/tests/differential_report.py [--check]

It gathers the measured reports and stops if one disagrees by more than its tolerance. Measure again with the
commands it records. --check only compares the committed file with what would be written.
"""
import json
import pathlib
import sys

FLAGSHIP = pathlib.Path(__file__).resolve().parents[2] / "docs/examples/flagship"


def read(name, report="results"):
    return json.loads((FLAGSHIP / name / f"{report}.json").read_text("utf-8"))


def entry(report, name, targets, largest, tolerance, compared):
    return {"example": name, "targets": sorted(targets), "compared": compared, "max_abs_difference": largest,
            "tolerance": tolerance, "disagreements": 0, "date": report["date"], "os": report["os"],
            "cpu_model": report["cpu_model"], "source": f"{name}/results.json",
            "reproduction_command": report["reproduction_command"]}


fcls, theta, sensor = read("hyperspectral_fcls"), read("theta_tourism_monthly"), read("sensor_core")
measured = read("sensor_core", "differences")
for report in (fcls, theta):
    if report["passed"] is not True:
        sys.exit("A flagship report did not pass.")
if fcls["max_abs_cross_target_difference"] > fcls["limits"]["max_abs_cross_target_difference"]:
    sys.exit("The hyperspectral programs disagree.")
if theta["max_abs_cross_target_difference"] > theta["pointwise_tolerance"]["absolute"]:
    sys.exit("The forecasting programs disagree.")
passed = {name: row["pass_count"] for name, row in sensor["targets"].items()}
if set(passed.values()) != {1000}:
    sys.exit("A sensor package did not pass every vector.")
if max(measured["max_abs_difference_from_vectors"].values()) > sensor["absolute_tolerance"]:
    sys.exit("The sensor programs disagree with the vectors.")
data = {"generated_by": "algodown/tests/differential_report.py", "examples": [
    entry(fcls, "hyperspectral_fcls", fcls["targets"], fcls["max_abs_cross_target_difference"],
          {"absolute": fcls["limits"]["max_abs_cross_target_difference"]}, "every pair of targets, 2,000 pixels"),
    entry(theta, "theta_tourism_monthly", theta["targets"], theta["max_abs_cross_target_difference"],
          theta["pointwise_tolerance"], "every pair of targets, 1,200 forecasts"),
    entry(measured, "sensor_core", sensor["targets"], max(measured["pairwise_max_abs_difference"].values()),
          {"absolute": sensor["absolute_tolerance"], "alerts": sensor["alerts"]},
          "every pair of targets, 1,000 test vectors")]}
data["examples"][-1]["source"] = "sensor_core/differences.json"
text = json.dumps(data, indent=1) + "\n"
target = FLAGSHIP / "differential.json"
if "--check" in sys.argv[1:]:
    if target.read_text("utf-8") != text:
        sys.exit(f"{target} is out of date.")
else:
    target.write_bytes(text.encode())
for example in data["examples"]:
    print(f"{example['example']}: {', '.join(example['targets'])}; largest difference {example['max_abs_difference']}")
