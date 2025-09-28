# Step-envelope AM modulation demo
#
# This cell generates an AM waveform where a high-frequency carrier
# is multiplied by a *stepwise* outer envelope with three levels.
# It overlays the (piecewise-constant) upper/lower envelopes and
# marks the step boundaries. A runnable .py script is saved for download.

import numpy as np
import matplotlib.pyplot as plt
from pathlib import Path

# ---------- Parameters you can tweak ----------
fs = 40000        # sample rate (Hz)
dur = 1.2         # total time (s)
fc = 150.0        # carrier frequency (Hz)

# Step envelope: three levels across thirds of the record
step_edges = np.array([0.0, 1/3, 2/3, 1.0]) * dur  # in seconds
# amplitude scale for each segment (keep >0)
step_levels = np.array([0.3, 1.0, 0.6])

# Composite-like timing (sync, back porch, active, front porch)
sync_frac = 4.7e-6 / (63.556e-6)
back_frac = 4.7e-6 / (63.556e-6)
active_frac = 52.6e-6 / (63.556e-6)
front_frac = 1.5e-6 / (63.556e-6)
composite_fracs = np.array([sync_frac, back_frac, active_frac, front_frac])
composite_fracs /= composite_fracs.sum()
composite_edges = np.concatenate(([0.0], np.cumsum(composite_fracs))) * dur

# ---------- Build signals ----------
t = np.arange(0, dur, 1/fs)
time_axis = np.arange(t.size)

# piecewise-constant envelope
envelope = np.zeros_like(t)
for i in range(len(step_levels)):
    start = step_edges[i]
    end = step_edges[i+1]
    mask = (t >= start) & (t < end if i < len(step_levels)-1 else t <= end)
    envelope[mask] = step_levels[i]

fc_full = fc * 0.25
carrier_full = np.sin(2*np.pi*fc_full*t)
am_signal_full = envelope * carrier_full

carrier_zoom = np.sin(2*np.pi*fc*t)
am_signal_zoom = envelope * carrier_zoom

# Composite-style truncated waveform with random active level each run
sync_level = 0.08
blank_level = 0.3
white_level = 0.9
black_level = 0.4
active_levels = np.random.uniform(0.45, 0.9, size=4)
comp_signal = np.zeros_like(t)

sync_end = int(composite_edges[1] * fs)
back_end = int(composite_edges[2] * fs)
active_end = int(composite_edges[3] * fs)

comp_signal[:sync_end] = sync_level * np.sin(2*np.pi*fc_full*t[:sync_end])
comp_signal[sync_end:back_end] = blank_level * np.sin(2*np.pi*fc_full*t[sync_end:back_end])
segment_edges = np.linspace(back_end, active_end, num=5, dtype=int)
for seg in range(4):
    seg_start = segment_edges[seg]
    seg_end = segment_edges[seg + 1]
    comp_signal[seg_start:seg_end] = active_levels[seg] * np.sin(2*np.pi*fc_full*t[seg_start:seg_end])
comp_signal[active_end:] = blank_level * np.sin(2*np.pi*fc_full*t[active_end:])

upper_env = envelope
lower_env = -envelope
step_samples = step_edges * fs
comp_samples = (composite_edges * fs).astype(int)

# ---------- Plot: full duration with step boundaries ----------
output_dir = Path("charts")
output_dir.mkdir(exist_ok=True)

plt.figure(figsize=(8, 6))
plt.plot(time_axis, am_signal_full, linewidth=1.6, label="Carrier")
plt.plot(time_axis, upper_env, linestyle="--", linewidth=1.0, label="Upper envelope")
plt.plot(time_axis, lower_env, linestyle="--", linewidth=1.0, label="Lower envelope")
for x in step_samples[1:-1]:
    plt.axvline(x, linestyle=":", linewidth=1.0)
plt.title("Amplitude Modulation (AM)")
plt.xlabel("Time")
plt.ylabel("Amplitude")
plt.legend(loc="upper left")
plt.tight_layout()
full_path = output_dir / "step_envelope_full.png"
plt.savefig(full_path, dpi=600)
plt.close()

# ---------- Plot: zoom around a boundary ----------
# choose the first boundary for zoom
zx = step_edges[1]
zw = 0.04  # +/- window around boundary (s)
mask = (t >= zx-zw) & (t <= zx+zw)
zx_sample = step_samples[1]

plt.figure(figsize=(8, 6))
plt.plot(time_axis[mask], am_signal_zoom[mask], linewidth=1.6, label="Carrier")
plt.plot(time_axis[mask], upper_env[mask], linestyle="--",
         linewidth=1.0, label="Upper envelope")
plt.plot(time_axis[mask], lower_env[mask], linestyle="--",
         linewidth=1.0, label="Lower envelope")
plt.axvline(zx_sample, linestyle=":", linewidth=1.0)
plt.title("Amplitude Modulation (AM)")
plt.xlabel("Time")
plt.ylabel("Amplitude")
plt.legend(loc="upper left")
plt.tight_layout()
zoom_path = output_dir / "step_envelope_zoom.png"
plt.savefig(zoom_path, dpi=600)
plt.close()

# ---------- Plot: composite-like modulation ----------

plt.figure(figsize=(8, 6))
plt.plot(time_axis, comp_signal, linewidth=1.2, label="Carrier")
plt.axvspan(comp_samples[0], comp_samples[1], color="#e0b0ff", alpha=0.3, label="Sync")
plt.axvspan(comp_samples[1], comp_samples[2], color="#ffcccc", alpha=0.3, label="Back porch")
plt.axvspan(comp_samples[2], comp_samples[3], color="#cce0ff", alpha=0.3, label="Active")
plt.axvspan(comp_samples[3], comp_samples[4], color="#ccffcc", alpha=0.3, label="Front porch")
plt.title("Composite Radio Frequency Modulation")
plt.xlabel("Time")
plt.ylabel("Amplitude")
plt.legend(loc="upper left")
plt.xticks([])

for level in (sync_level, blank_level, white_level, black_level):
    plt.axhline(level, linestyle="--", linewidth=0.75, color="#666666", alpha=0.5)

ax = plt.gca()
right_ax = ax.twinx()
right_ax.set_ylim(ax.get_ylim())
right_ax.set_yticks([sync_level, blank_level, black_level, white_level])
right_ax.set_yticklabels(["Sync", "Blanking", "Black", "White"])
right_ax.tick_params(axis="y", labelsize=10)
right_ax.set_ylabel("Levels")

plt.tight_layout()
composite_path = output_dir / "composite_like.png"
plt.savefig(composite_path, dpi=600)
plt.close()

print(f"Saved charts to {full_path}, {zoom_path}, and {composite_path}")
