"""Generate the looped training jump-jet exhaust, with a seamless spectral noise bed."""
import wave
from pathlib import Path
import numpy as np

rate=24000
count=rate*2
rng=np.random.default_rng(14)
hz=np.fft.rfftfreq(count,1/rate)
phase=rng.uniform(0,2*np.pi,hz.size)
envelope=(1-np.exp(-hz/60))*(.72*np.exp(-hz/670)+.20*np.exp(-((hz-1570)/720)**2))
noise=np.fft.irfft(envelope*np.exp(1j*phase),n=count)
t=np.arange(count)/rate
pcm=noise/np.max(np.abs(noise))*.70 + .12*np.sin(2*np.pi*68*t) + .067*np.sin(2*np.pi*136*t)
with wave.open(str(Path(__file__).with_name("JetThrust.wav")),"wb") as out:
    out.setparams((1,2,rate,0,"NONE","not compressed"))
    out.writeframes(np.int16(pcm*27000).tobytes())
