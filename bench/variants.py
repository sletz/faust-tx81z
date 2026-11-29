"""The Faust C++ variants the benchmark compiles: (tag, compiler, options).

  faust       $FAUST (default `faust`), default options
  faustopt    $FAUST with $FAUST_TUNED_OPTS (the options fcautotool elected)
  faustrs     $FAUSTRS (default `faust-rs`)
  faustmd     $FAUST_MASTER_DEV, a Faust built from master-dev
  faustmdopt  $FAUST_MASTER_DEV with $FAUST_MASTER_DEV_TUNED_OPTS
Variants whose compiler or options are not set are left out.
"""

import os
import shlex


def faust_variants():
    faust = os.environ.get("FAUST", "faust")
    faustrs = os.environ.get("FAUSTRS", "faust-rs")
    master = os.environ.get("FAUST_MASTER_DEV")
    tuned = os.environ.get("FAUST_TUNED_OPTS")
    master_tuned = os.environ.get("FAUST_MASTER_DEV_TUNED_OPTS")
    variants = [("faust", faust, [])]
    if tuned:
        variants.append(("faustopt", faust, shlex.split(tuned)))
    variants.append(("faustrs", faustrs, []))
    if master:
        variants.append(("faustmd", master, []))
        if master_tuned:
            variants.append(("faustmdopt", master, shlex.split(master_tuned)))
    return variants
