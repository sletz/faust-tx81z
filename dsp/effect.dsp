// The shared output stage of tx81z.dsp, as a standalone DSP for hosts that
// take the effect as a separate file (faustprobe --effect).
tx = library("tx81z.dsp");
process = tx.effect;
