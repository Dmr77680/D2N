package dev.nxnative.android;

import android.os.Build;

import java.io.BufferedReader;
import java.io.FileReader;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * D2N: an overclocked Adreno, told by the top of its clock table (KGSL's sysfs, Hz) against the highest clock the chip ships with. Overclocking tools (Konabess and the like)
 * add levels above the rated ones, and the GPU clock floor (DM_VK_GPU_FLOOR: the highest level while a frame's work runs; on a host-DCVS Adreno 6xx only "highest" exists)
 * then holds the added level the whole game. A Retroid Pocket 5 (Snapdragon 865, Adreno 650 rated 587 MHz) at 905 MHz restarted twice in an evening that way, once in a race
 * and once waiting in an online lobby, with nothing in the log (2026-12-01, D2N 1.0.7; every log of that console: "GPU MHz 905/905", "GPU clock floor KGSL 100 %").
 * Game settings › Performance › GPU at full speed (Prefs.gpuFull) is off by default where this finds an overclock. The pace line reads the same files (vka_perf.c)
 */
final class GpuClock {
    private GpuClock() {}

    // The highest rated clock (MHz) of each model, on its fastest chip: Adreno 650 587 (Snapdragon 865), 646 (865+), 670 (870); 640 585 (855), 675 (855+, 860); 630 710 (845)
    private static final String[] MODEL = {"650", "640", "630"};
    private static final int[] RATED = {670, 675, 710};
    // The same models by chip, where gpu_model cannot be read (Build.SOC_MODEL)
    private static final String[] SOC = {"SM8250", "SM8150", "SDM845"};

    private static volatile boolean read;
    private static volatile String found;

    private static String line(String path) {
        try (BufferedReader r = new BufferedReader(new FileReader(path))) {
            String s = r.readLine();
            return s == null ? null : s.trim();
        } catch (Exception e) {
            return null;
        }
    }

    /** The top of the clock table in MHz (the available frequencies, not the thermal cap of the moment), 0 when no file can be read */
    private static int topMhz() {
        long top = 0;
        for (String p : new String[] {"/sys/class/kgsl/kgsl-3d0/gpu_available_frequencies", "/sys/class/kgsl/kgsl-3d0/devfreq/available_frequencies"}) {
            String s = line(p);
            if (s == null) continue;
            for (String f : s.split("\\s+")) { try { top = Math.max(top, Long.parseLong(f)); } catch (NumberFormatException ignored) { } }
            if (top > 0) break;
        }
        if (top == 0) {
            String s = line("/sys/class/kgsl/kgsl-3d0/max_gpuclk");
            if (s == null) s = line("/sys/class/kgsl/kgsl-3d0/devfreq/max_freq");
            if (s != null) { try { top = Long.parseLong(s); } catch (NumberFormatException ignored) { } }
        }
        return (int) (top / 1000000L);
    }

    /** "Adreno 650 at 905 MHz, rated up to 670 MHz" when the top clock is more than 5 % above the model's rated one; null for a stock clock, a model not in the table or
     *  files that cannot be read (the GPU at full speed then, as before) */
    static String overclock() {
        if (read) return found;
        String r = null;
        try {
            int k = -1;
            String m = line("/sys/class/kgsl/kgsl-3d0/gpu_model");
            Matcher x = m == null ? null : Pattern.compile("(?i)adreno\\D*(\\d{3})").matcher(m);
            if (x != null && x.find()) { for (int i = 0; i < MODEL.length; i++) if (MODEL[i].equals(x.group(1))) k = i; }   // a model named: only the table decides
            else for (int i = 0; i < SOC.length; i++) if (SOC[i].equalsIgnoreCase(Build.SOC_MODEL)) k = i;                    // no model named: the chip
            int mhz = k < 0 ? 0 : topMhz();
            if (k >= 0 && mhz > RATED[k] * 105 / 100) r = "Adreno " + MODEL[k] + " at " + mhz + " MHz, rated up to " + RATED[k] + " MHz";
        } catch (Exception ignored) {
            r = null;
        }
        found = r;
        read = true;
        return r;
    }
}
