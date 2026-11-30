"""Narrow adaptations of the pinned upstream WebPanel frontend."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent
SENSOR_CARD = """    <div class="card">
      <h3><span class="ico">&#127777;</span> Sensors</h3>
      <div class="row"><span class="lbl">Temperature</span><span class="val" id="sn-temp">--</span></div>
      <div class="row"><span class="lbl">Humidity</span><span class="val" id="sn-hum">--</span></div>
      <div class="row"><span class="lbl">Pressure</span><span class="val" id="sn-pres">--</span></div>
      <div class="row"><span class="lbl">Baro temperature</span><span class="val" id="sn-ptemp">--</span></div>
      <div class="row"><span class="lbl">Acceleration</span><span class="val" id="sn-accel">--</span></div>
      <div class="row"><span class="lbl">Rotation</span><span class="val" id="sn-gyro">--</span></div>
      <div class="row"><span class="lbl">Magnetic field</span><span class="val" id="sn-mag">--</span></div>
      <div class="row"><span class="lbl">Updated</span><span class="val" id="sn-time">--</span></div>
    </div>
  </div>
</div>
"""


def adapt(data):
    def replace_range(start, end, replacement):
        nonlocal data
        if data.count(start) != 1 or data.count(end) != 1:
            raise ValueError("Pinned frontend function boundary changed")
        a, b = data.index(start), data.index(end)
        if b <= a:
            raise ValueError("Pinned frontend ordering changed")
        data = data[:a] + replacement + "\n" + data[b:]

    replace_range("function fetchFiles(){", "function initTerminal(){",
                  (ROOT / "files.js").read_text())
    replace_range("function initTerminal(){", "function renewDhcp(){",
                  (ROOT / "terminal.js").read_text())
    replace_range("function renewDhcp(){", "var uz=$('upload-zone');",
                  (ROOT / "sensors.js").read_text())
    replace_range('    <div class="card">\n      <h3><span class="ico">&#9889;</span> Quick Actions</h3>',
                  "<!-- TERMINAL -->", SENSOR_CARD)
    replace_range("<!-- NETWORK -->", '<div class="toast" id="toast"></div>', "")
    data, removed = re.subn(r"\$\('net-\w+'\)\.textContent=d\.\w+;", "", data)
    if removed != 5:
        raise ValueError("Pinned network-tab updates changed")
    data, removed = re.subn(r"^\.net-if.*\n", "", data, flags=re.M)
    if removed != 2:
        raise ValueError("Pinned network-tab styles changed")
    link = '  <a href="#network" data-p="network">Network</a>\n'
    load = "fetchSysInfo();\nfetchFiles();\n"
    if data.count(link) != 1 or data.count(load) != 1:
        raise ValueError("Pinned navigation or startup changed")
    data = data.replace(link, "").replace(
        load, load + "fetchSensors();\nsetInterval(fetchSensors,5000);\n")
    data = data.replace("if(d.version)", "if(d.error)throw new Error(d.error);\n        if(d.version)")
    data = data.replace("x.onerror=function(){};", "x.onerror=function(){toast('System info request failed',true);};")
    data = data.replace("/mnt", "/home/operator").replace("SmartFS", "LittleFS")
    data = data.replace('src="/xterm.min.js"', 'src="/xterm.min.js.gz"')
    data = data.replace("/data/www (ROMFS)", "/data/www (LittleFS + BINFS)")
    data = data.replace('font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif',
                        'font-family:"Segoe UI",Aptos,Calibri,-apple-system,BlinkMacSystemFont,sans-serif')
    data = data.replace("font-family:monospace", 'font-family:Consolas,"Courier New",Courier,monospace')
    colors = {
        "#1a1a2e": "--cp-bg", "#e0e0e0": "--cp-text", "#5dade2": "--cp-link",
        "#16213e": "--cp-surface", "#0f3460": "--cp-border", "#e94560": "--cp-accent",
        "#7ec8e3": "--cp-text-soft", "#8899aa": "--cp-text-muted",
        "#0f1b33": "--cp-bg-elevated", "#c0d0e0": "--cp-text",
        "#1e4d2b": "--cp-surface-soft", "#4ade80": "--cp-success",
        "#4d3e1e": "--cp-surface-soft", "#fbbf24": "--cp-warning",
        "#0d1117": "--cp-bg-elevated", "#556": "--cp-text-soft",
        "#fff": "--cp-accent-fg", "#c73852": "--cp-accent-hover",
        "#1a4a80": "--cp-accent-soft", "#667": "--cp-text-soft",
    }
    data = re.sub(r"(?<!&)#[0-9a-fA-F]{3,8}\b",
                  lambda m: "var(" + colors[m[0]] + ")", data)
    data = re.sub(r"rgba\([^)]*\)", "var(--cp-accent-soft)", data)
    data = data.replace("solid transparent", "solid var(--cp-bg-elevated)")
    data = data.replace("border-radius:8px", "border-radius:0.625rem")
    data = data.replace("border-radius:4px", "border-radius:0.625rem")
    data = data.replace(".card{", ".card{box-shadow:0 0 2px var(--cp-border);")
    data = data.replace("gap:14px", "gap:16px")
    theme = """<script>
  (() => {
    const param = new URLSearchParams(window.location.search).get("clawpilotTheme");
    const theme =
      param || (window.matchMedia("(prefers-color-scheme: dark)").matches ? "dark" : "light");
    document.documentElement.setAttribute("data-theme", theme);
  })();
</script>
"""
    data = data.replace("<head>", "<head>\n" + theme, 1)
    data = data.replace("<style>", "<style>\n" + (ROOT / "theme.css").read_text(), 1)
    return data
