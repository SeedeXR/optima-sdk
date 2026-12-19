# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""Run by the Python Editor Script Plugin when the editor starts: adds the optima menu."""
import unreal

import optima_unreal

try:
    optima_unreal.register_menus()
except Exception as e:  # never stop the editor from starting
    unreal.log_error(f"optima: could not add the menu: {e}")
