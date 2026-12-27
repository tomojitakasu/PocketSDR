#!/usr/bin/env python3
#
#  unit test driver for correlation with wide IF samples
#
import sys, unittest
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'python'))
import sdr_func


class WideSampleTest(unittest.TestCase):
    # correlate a signal whose low four bits contain no code -------------------
    def check_prompt(self, amplitude, ix):
        code = np.array([1, -1, -1, 1, 1, 1, 1, -1] * 8, dtype='complex64')
        code_fft = np.conj(np.fft.fft(code)).astype('complex64')
        data = np.roll(code * amplitude, ix)
        args = (data, ix, len(code), 64000.0, 0.0, 0.0)
        corr = sdr_func.corr_fft(*args, code_fft)
        np.testing.assert_allclose(corr[0], amplitude, rtol=1e-6)
        corr = sdr_func.corr_std(*args, code, [0])
        np.testing.assert_allclose(corr[0], amplitude, rtol=1e-6)

    # INT8X2 and CS16 values must not wrap into signed nibbles -----------------
    def test_wide_samples(self):
        for amplitude in (32-16j, 4096+8192j):
            with self.subTest(amplitude=amplitude):
                self.check_prompt(amplitude, 0)

    # the Python correlator must handle blocks crossing the buffer end ---------
    def test_wrapped_block(self):
        self.check_prompt(0+256j, 5)


if __name__ == '__main__':
    unittest.main()
