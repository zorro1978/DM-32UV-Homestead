#!/usr/bin/env python3
"""Assemble a single self-contained HTML download; Python only needed for development."""
from pathlib import Path
p = Path(__file__).resolve().parent
t = (p / "dispatch.html.in").read_text(encoding="utf-8")
for key, file in [("CORE", "dispatch-core.js"), ("COV_CORE", "coverage-core.js"), ("BATT_CORE", "battery-core.js"), ("LOG_CORE", "calllog-core.js"), ("UI", "dispatch-ui.js"), ("GEOCORE", "geofence-core.js"), ("GEOUI", "geofence-ui.js"), ("SYNC_CORE", "geofence-sync-core.js"), ("SYNC_UI", "geofence-sync-ui.js"), ("ANALYTICS_UI", "analytics-ui.js")]:
    js = (p / file).read_text(encoding="utf-8")
    assert "</script" not in js.lower()
    marker = "/* " + key + " */"
    assert t.count(marker) == 1
    t = t.replace(marker, js)
(p / "Homestead-Base-Station.html").write_text(t, encoding="utf-8")
