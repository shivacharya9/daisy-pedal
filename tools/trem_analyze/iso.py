# ISO 226:2003 equal-loudness contour at 70 phon, as a weight in dB vs 1 kHz.
import numpy as np
F=[50,63,80,100,125,160,200,250,315,400,500,630,800,1000,1250,1600,2000,2500,3150,4000,5000,6300,8000,10000]
SPL70=[91.2,87.9,84.9,82.0,79.6,77.6,75.9,74.4,73.1,72.0,71.0,70.4,70.1,70.0,71.6,72.7,70.0,67.5,66.5,67.7,70.0,74.5,79.0,80.0]
W=np.array([70-s for s in SPL70])  # dB weight
def w_db(f): return np.interp(np.log(f),np.log(F),W)
