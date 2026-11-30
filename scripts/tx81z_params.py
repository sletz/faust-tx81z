"""The 51 parameters of the Cmajor patch, read from its endpoint annotations.

`reference/cmajor/TX81Z.cmajor` is the single source of truth for names,
ranges and defaults: the parity tests derive both the Cmajor and the Faust
side from it, and `check_faust_params()` verifies that `dsp/tx81z.dsp` exposes
exactly the same controls.
"""

import pathlib
import re
import subprocess

ROOT = pathlib.Path(__file__).resolve().parent.parent
CMAJOR_SOURCE = ROOT / "reference" / "cmajor" / "TX81Z.cmajor"

_ENDPOINT = re.compile(
    r"input event (?:float|int)\s+(\w+)\s+\[\[\s*(.*?)\s*\]\];")
_FIELD = re.compile(r'(\w+)\s*:\s*("[^"]*"|-?[\d.]+)')


def cmajor_parameters(source=CMAJOR_SOURCE):
    """[{id, name, min, max, step, init}] in declaration order."""
    params = []
    for endpoint, annotation in _ENDPOINT.findall(pathlib.Path(source).read_text()):
        fields = {k: v.strip('"') if v.startswith('"') else float(v)
                  for k, v in _FIELD.findall(annotation)}
        params.append({"id": endpoint, "name": fields["name"], "min": fields["min"],
                       "max": fields["max"], "step": fields.get("step", 0.0),
                       "init": fields["init"]})
    return params


def faust_path(param):
    """The faustprobe path of a parameter: Volume lives in the effect."""
    label = param["name"].replace(" ", "_")
    return "/effect/" + label if param["id"] == "volumeIn" else "/TX81Z/" + label


def list_faust_params(faustprobe, dsp):
    out = subprocess.run([faustprobe, "--list-params", str(dsp)], check=True,
                         capture_output=True, text=True, cwd=ROOT).stdout
    rows = {}
    for line in out.splitlines()[1:]:
        cols = line.split()
        if len(cols) == 6:
            rows[cols[0]] = tuple(float(c) for c in cols[2:])
    return rows


def check_faust_params(faustprobe="faustprobe"):
    """Returns a list of mismatches between the Cmajor annotations and Faust."""
    faust = {**list_faust_params(faustprobe, ROOT / "dsp" / "tx81z.dsp"),
             **list_faust_params(faustprobe, ROOT / "dsp" / "effect.dsp")}
    errors = []
    for p in cmajor_parameters():
        path = faust_path(p)
        if path not in faust:
            errors.append(f"{p['id']}: no Faust control {path}")
            continue
        init, lo, hi, _step = faust[path]
        if (init, lo, hi) != (p["init"], p["min"], p["max"]):
            errors.append(f"{p['id']}: Cmajor init/min/max {p['init']}/{p['min']}/{p['max']}, "
                          f"Faust {init}/{lo}/{hi}")
    return errors


def check_web_params():
    """Mismatches between the Cmajor annotations and web/tx81z-params.json,
    which carries them for the web view (its parameters' ranges and defaults)."""
    import json
    web = {p["id"]: p for p in json.loads((ROOT / "web" / "tx81z-params.json").read_text())}
    errors = []
    for p in cmajor_parameters():
        w = web.get(p["id"])
        if w is None:
            errors.append(f"{p['id']}: missing from web/tx81z-params.json")
        elif any(w[k] != p[k] for k in ("name", "min", "max", "step", "init")):
            errors.append(f"{p['id']}: web/tx81z-params.json differs from the Cmajor annotations")
    return errors


if __name__ == "__main__":
    problems = check_faust_params() + check_web_params()
    print("\n".join(problems) or f"{len(cmajor_parameters())} parameters match")
    raise SystemExit(1 if problems else 0)
