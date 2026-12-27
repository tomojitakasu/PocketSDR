#!/usr/bin/env python3
#
#  unit test driver for digital IF file reads
#
import sys, tempfile, unittest
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'python'))
import sdr_func


class ReadDataTest(unittest.TestCase):
    # read a short IF recording at 8 samples/s ---------------------------------
    def check_read(self, raw, fmt, IQ, expected, T=0.0, toff=0.0):
        with tempfile.TemporaryDirectory() as directory:
            file = Path(directory) / 'if.bin'
            dtype = np.int16 if fmt == 'CS16' else np.int8
            np.array(raw, dtype=dtype).tofile(file)
            data = sdr_func.read_data(file, 8, IQ, T, toff, fmt)
        self.assertEqual(data.dtype, np.complex64)
        np.testing.assert_array_equal(data, expected)

    # round the offset and duration before converting to byte positions --------
    def test_fractional_samples(self):
        raw = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]
        for fmt, IQ, expected in (
            ('INT8', 1, [1, 2, 3]),
            ('INT8', 2, [2-3j, 4-5j, 6-7j]),
            ('INT8X2', 2, [2-3j, 4-5j, 6-7j]),
            ('CS16', 2, [2+3j, 4+5j, 6+7j])):
            with self.subTest(fmt=fmt, IQ=IQ):
                self.check_read(raw, fmt, IQ, expected, 2.5 / 8, 0.75 / 8)

    # explicit interleaved formats imply IQ even for a non-zero IF -------------
    def test_format(self):
        self.check_read([1, -128], 'INT8X2', 1, [1+128j])
        self.check_read([1, -32768], 'CS16', 1, [1-32768j])

    # return no samples when starting past the end of the recording ------------
    def test_past_end(self):
        self.check_read([1, 2], 'INT8X2', 2, [], toff=2 / 8)
        self.check_read([1, 2], 'CS16', 2, [], toff=2 / 8)

    # keep all 4092 samples despite the MHz to Hz conversion --------------------
    def test_code_period(self):
        fs, T, N = 4.092 * 1e6, 1e-3, 4092
        buff = np.ones(2 * N, dtype='complex64')
        code_fft = np.ones(2 * N, dtype='complex64')
        P = sdr_func.search_code(code_fft, T, buff, 0, fs, 0.0, [0.0])
        self.assertEqual(P.shape, (1, N))

    # never combine a trailing I with the preceding Q --------------------------
    def test_partial_sample(self):
        for fmt, expected in (('INT8X2', [1-2j, 3-4j]), ('CS16', [1+2j, 3+4j])):
            for n in (1, 3, 5):
                with self.subTest(fmt=fmt, n=n):
                    raw = list(range(1, n + 1))
                    self.check_read(raw, fmt, 2, expected[:n // 2])
                    self.check_read(raw, fmt, 2, [], (n // 2 + 1) / 8)


if __name__ == '__main__':
    unittest.main()
