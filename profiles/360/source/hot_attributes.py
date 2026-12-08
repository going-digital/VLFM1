from pathlib import Path
import re
import sys

src, dst = map(Path, sys.argv[1:3])
ir = src.read_text()
if len(sys.argv) == 3:
    hot = {
        "app_render", "fmpm_render_chunk", "fmpm_render_parallel",
        "fmpm_effect_process", "fmpm_effect_job", "fmpm_mix_reverb",
        "fmpm_apply_inserts", "fmpm_read_midi", "fmpm_breath_display",
        "render_block", "fm1_alnk0_irq", "fm1_timer5_irq",
        "uac_mix", "uac_render_start", "uac_write", "uac_push", "uac_irq",
        "fm1_cpu1_run", "fm1_cpu1_wait", "fmpm_audio_word",
    }
    groups = {int(n): a for n, a in re.findall(r"^attributes #(\d+) = \{ (.*) \}$", ir, re.M)}
    adjusted = {}
    def tune(match):
        line, name, number = match[0], match[1], int(match[2])
        if name not in hot or number not in groups or "minsize" not in groups[number]:
            return line
        group = adjusted.setdefault(number, max(groups.keys() | adjusted.values()) + 1)
        return line[:match.start(2) - match.start(0)] + str(group) + line[match.end(2) - match.start(0):]
    ir = re.sub(r"^define [^\n]*?@([a-zA-Z_][a-zA-Z_0-9]*)\([^\n]*? #(\d+)(?: |$)[^\n]*$", tune, ir, flags=re.M)
    ir += "\n" + "".join(
        f"attributes #{new} = {{ {re.sub(r'(^| )minsize(?= |$)', '', groups[old]).strip()} }}\n"
        for old, new in adjusted.items()
    )
    print(f"Tuned {len(adjusted)} hot platform attribute groups")
dst.write_text(ir)
