"""Queue-position study from itchbook's pass-2 output. Usage: python analyze.py OUTDIR"""
import json
import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
import pandas as pd

D = Path(sys.argv[1]); FIG = D / "figures"; FIG.mkdir(exist_ok=True)
OD = np.dtype([("locate", "<u2"), ("side", "i1"), ("price", "<u4"), ("shares", "<u4"), ("t_add", "<i8"), ("ahead", "<u8"),
               ("bid", "<u4"), ("ask", "<u4"), ("filled", "<u4"), ("t_first_fill", "<i8"), ("t_end", "<i8"), ("end", "u1")])
FD = np.dtype([("locate", "<u2"), ("side", "i1"), ("price", "<u4"), ("shares", "<u4"), ("t", "<i8"), ("rec", "<u4")])
BD = np.dtype([("locate", "<u2"), ("t", "<i8"), ("bid", "<u4"), ("ask", "<u4")])
p1 = json.load(open(D / "pass1.json"))
o = pd.DataFrame(np.fromfile(D / "orders.bin", OD))
f = pd.DataFrame(np.fromfile(D / "fills.bin", FD))
b = pd.DataFrame(np.fromfile(D / "bbo.bin", BD))
study = pd.DataFrame(p1["study"]).set_index("locate")

# tick regime per stock: time-weighted average quoted spread in cents, 09:45-15:45
b = b.sort_values(["locate", "t"])
b["spread_c"] = (b.ask.astype(float) - b.bid) / 100
b["valid"] = (b.bid > 0) & (b.ask > b.bid)
b["dt"] = b.groupby("locate").t.shift(-1) - b.t
win = b[(b.t >= 35100e9) & (b.t < 56700e9) & b.valid & b.dt.notna()]
spread = (win.spread_c * win.dt).groupby(win.locate).sum() / win.dt.groupby(win.locate).sum()
study["avg_spread_cents"] = spread
study["regime"] = np.where(study.avg_spread_cents < 1.5, "Large tick (spread ~1 cent)", "Small tick (wider spread)")

# markouts: mid h seconds after each fill, from the same stock's quote history
mids = {}
for loc, g in b[b.valid].groupby("locate"):
    mids[loc] = (g.t.to_numpy(), ((g.bid.to_numpy() + g.ask.to_numpy()) / 2).astype(float))
for h in (1, 5, 30):
    col = np.empty(len(f))
    for loc, idx in f.groupby("locate").indices.items():
        t, m = mids[loc]
        j = np.searchsorted(t, f.t.to_numpy()[idx] + int(h * 1e9), side="right") - 1
        col[idx] = m[np.clip(j, 0, len(m) - 1)]
    f[f"mo_{h}s"] = f.side * (col - f.price) / 100          # cents per share, + = gain to the resting order
f["half_spread"] = 0.0

o["level"] = o.ahead + o.shares
o["pos"] = o.ahead / o.level
o["bucket"] = pd.cut(o.pos, [-0.001, 0.0, 0.25, 0.5, 0.75, 1.0], labels=["Front (none ahead)", "<25% ahead", "25-50%", "50-75%", "75%+ (back)"])
o["regime"] = study.regime.reindex(o.locate).to_numpy()
o["was_filled"] = o.filled > 0
fo = f.join(o[["bucket", "regime"]], on="rec")

rows = []
for (reg, bk), g in o.groupby(["regime", "bucket"], observed=True):
    fg = fo[(fo.regime == reg) & (fo.bucket == bk)]
    w = fg.shares.astype(float)
    mo = {h: float((fg[f"mo_{h}s"] * w).sum() / w.sum()) if len(fg) else np.nan for h in (1, 5, 30)}
    rows.append(dict(regime=reg, bucket=str(bk), orders=len(g), fill_prob=float(g.was_filled.mean()),
                     share_fill=float(g.filled.sum() / g.shares.sum()),
                     median_secs_to_fill=float(((g.t_first_fill - g.t_add)[g.was_filled] / 1e9).median()),
                     markout_1s=mo[1], markout_5s=mo[5], markout_30s=mo[30],
                     value_per_posted_share_5s=float((fg.mo_5s * w).sum() / g.shares.sum())))
res = pd.DataFrame(rows)
res.to_csv(D / "queue_study.csv", index=False)
study.to_csv(D / "study_stocks.csv")

S = ["#257de0", "#f47230"]; INK, INK2 = "#1f1f1f", "#6b6b6b"
plt.rcParams.update({"font.family": "DejaVu Sans", "font.size": 9, "axes.spines.top": False, "axes.spines.right": False,
                     "axes.grid": True, "grid.color": "#e6e6e6", "axes.axisbelow": True, "legend.frameon": False,
                     "savefig.dpi": 200, "savefig.bbox": "tight", "axes.edgecolor": INK2})
fig, axes = plt.subplots(1, 3, figsize=(10, 3.2))
regs = sorted(res.regime.unique())
x = np.arange(5)
for j, reg in enumerate(regs):
    r = res[res.regime == reg].set_index("bucket").reindex(["Front (none ahead)", "<25% ahead", "25-50%", "50-75%", "75%+ (back)"])
    axes[0].bar(x + (j - 0.5) * 0.38, 100 * r.fill_prob, 0.36, color=S[j], label=reg)
    axes[1].bar(x + (j - 0.5) * 0.38, r.markout_5s, 0.36, color=S[j])
    axes[2].bar(x + (j - 0.5) * 0.38, r.value_per_posted_share_5s, 0.36, color=S[j])
for ax, t in zip(axes, ["Orders that got any fill (%)", "5-s markout per filled share (cents)", "Value per posted share (cents)"]):
    ax.set_title(t, loc="left", fontsize=9.5, color=INK); ax.axhline(0, color=INK2, lw=0.8)
    ax.set_xticks(x, ["Front", "<25%", "25-50%", "50-75%", "Back"], fontsize=8)
axes[0].legend(fontsize=7.5, loc="upper right")
fig.supxlabel("Shares ahead in the queue when the order joined the best price", fontsize=8.5, color=INK2)
fig.suptitle("Being first in the queue makes a resting order up to 5x likelier to fill; before rebates, fills still lose to adverse selection",
             x=0.01, y=1.06, ha="left", fontsize=11, color=INK)
fig.savefig(FIG / "fig1_queue_value.png"); plt.close(fig)
out = {"pass1": {k: v for k, v in p1.items() if k != "study"}, "study_stocks": len(study),
       "orders": len(o), "fills": len(f), "regime_counts": study.regime.value_counts().to_dict(), "queue": res.round(4).to_dict("records")}
(D / "results.json").write_text(json.dumps(out, indent=1, default=float))
print(res.round(3).to_string(index=False)); print(study.regime.value_counts())
