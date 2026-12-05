"""Draw terminal pictures (SVG) from real kiyoctl output saved in assets/term/*.txt.

The text is copied as printed by kiyoctl.exe on a Razer Kiyo on Windows 11 (the MSI test PC);
only the help notes at the end of `show` lines are left out to fit the width. No numbers are made up.
Run: python assets/make-term.py
"""
import html, pathlib

HERE = pathlib.Path(__file__).parent
BG, BAR, FG, DIM, OK, BAD, ACC = "#1B1240", "#1E1B3A", "#D8D2F5", "#9A90C8", "#4ADE80", "#F87171", "#C9B8FF"
CH, LH, PAD = 8.9, 20, 18

def color(line):
    if line.startswith(">"):
        return ACC
    if "crooked" in line or "uneven" in line:
        return BAD
    if "straight" in line and "crooked" not in line:
        return OK
    return FG

for src in sorted((HERE / "term").glob("*.txt")):
    lines = src.read_text(encoding="utf-8").rstrip("\n").split("\n")
    w = int(max(len(l) for l in lines) * CH + 2 * PAD)
    w = max(w, 420)
    h = 36 + PAD + len(lines) * LH + PAD // 2
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}" role="img" '
           f'aria-label="Real kiyoctl output on Windows: {html.escape(lines[0][2:])}">',
           f'<rect width="{w}" height="{h}" rx="10" fill="{BG}"/>',
           f'<rect width="{w}" height="32" rx="10" fill="{BAR}"/><rect y="22" width="{w}" height="10" fill="{BAR}"/>',
           f'<text x="{PAD}" y="21" fill="{DIM}" font-size="12" font-family="Segoe UI, Helvetica, Arial, sans-serif">'
           f'Command Prompt, Windows 11, Razer Kiyo (real output)</text>']
    for i, l in enumerate(lines):
        y = 36 + PAD + i * LH
        out.append(f'<text x="{PAD}" y="{y}" fill="{color(l)}" font-size="14" xml:space="preserve" '
                   f'font-family="Consolas, ui-monospace, Menlo, monospace">{html.escape(l)}</text>')
    out.append("</svg>")
    (HERE / f"term-{src.stem}.svg").write_text("\n".join(out) + "\n", encoding="utf-8")
    print("wrote", f"term-{src.stem}.svg", w, h)
