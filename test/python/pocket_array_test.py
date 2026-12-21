#!/usr/bin/env python3
#
#  Tests for the antenna array simulator
#
import sys
import unittest
from pathlib import Path
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'python'))
import pocket_array as pa

class ArrayTest(unittest.TestCase):
    pos = pa.ANT_POS_6
    beam = np.deg2rad([59, 28])
    jammer = np.deg2rad([319, 26])

    # compute weights for the seven-element array -----------------------------
    def weights(self, mode, jammers, cone=45):
        return pa.compute_weights(pa.lam, self.pos, *self.beam, [1] * 7,
            jammers, mode, cone)

    # verify beam response, null, noise gain and sidelobe objectives ----------
    def test_sidelobes(self):
        a = pa.steering_vec(pa.lam, self.pos, *self.beam)
        b = pa.steering_vec(pa.lam, self.pos, *self.jammer)
        A, area = pa.sidelobe_grid(pa.lam, tuple(self.pos), False, *self.beam, 45)
        levels = {}
        for mode in ('LCMV', 'ISL', 'MINIMAX'):
            w = self.weights(mode, [self.jammer])
            np.testing.assert_allclose([a @ w, b @ w], [7, 0], atol=1e-9)
            if mode == 'LCMV':
                ref = np.linalg.lstsq([a, b], [7, 0], rcond=None)[0]
                np.testing.assert_allclose(w, ref, atol=1e-9)
            loss = 20 * np.log10(np.linalg.norm(w) / np.linalg.norm(ref))
            self.assertLessEqual(loss, pa.WNG_LOSS_DB + 1e-5)
            power = np.abs(A @ w / 7)**2
            levels[mode] = 10 * np.log10([area @ power, power.max()])
        self.assertLess(levels['ISL'][0], levels['LCMV'][0])
        self.assertLess(levels['MINIMAX'][1], levels['LCMV'][1])
        self.assertAlmostEqual(levels['MINIMAX'][1], -8.37, delta=0.02)

    # ensure shaping still operates without jammers ---------------------------
    def test_no_jammers(self):
        np.testing.assert_allclose(self.weights('LCMV', []), self.weights('MVDR', []))
        for mode in ('ISL', 'MINIMAX'):
            self.assertFalse(np.allclose(self.weights(mode, [], 30),
                self.weights(mode, [], 60)))

    # distinguish redundant nulls from incompatible constraints ----------------
    def test_constraints(self):
        for mode in ('LCMV', 'ISL', 'MINIMAX'):
            with self.assertRaises(ValueError):
                self.weights(mode, [self.beam])
            np.testing.assert_allclose(self.weights(mode, [self.jammer] * 2),
                self.weights(mode, [self.jammer]), atol=1e-5)

    # preserve the same complex response at all satellites including element gain
    def test_multiple_satellites(self):
        extra = tuple(map(tuple, np.deg2rad([[170, 25], [270, 45]])))
        self.addCleanup(setattr, pa, 'ELE_GAIN_ON', pa.ELE_GAIN_ON)
        for pa.ELE_GAIN_ON in (False, True):
            A, area = pa.sidelobe_grid(pa.lam, tuple(self.pos), pa.ELE_GAIN_ON,
                *self.beam, 45, extra)
            levels = {}
            for mode in pa.MULTI_MODES:
                w = pa.compute_weights(pa.lam, self.pos, *self.beam, [1] * 7,
                    [self.jammer], mode, 45, extra)
                for az, el in (self.beam,) + extra:
                    gain = 10 ** (pa.ant_ele_gain(el) / 20)
                    response = gain * (pa.steering_vec(pa.lam, self.pos, az, el) @ w)
                    ref = 7 * 10 ** (pa.ant_ele_gain(self.beam[1]) / 20)
                    np.testing.assert_allclose(response, ref, atol=1e-9)
                null = pa.steering_vec(pa.lam, self.pos, *self.jammer) @ w
                self.assertLess(abs(null), 1e-9)
                power = np.abs(A @ w)**2
                levels[mode] = area @ power, power.max()
            self.assertLess(levels['ISL'][0], levels['LCMV'][0])
            self.assertLess(levels['MINIMAX'][1], levels['LCMV'][1])

    # exclude all satellite cones and handle full sky coverage ----------------
    def test_multiple_cones(self):
        args = (pa.lam, tuple(self.pos), False)
        dirs, grid, _ = pa.sky_grid(*args)
        A, _ = pa.sidelobe_grid(*args, 0, 0, 45, ((np.pi / 2, 0),))
        outside = np.maximum(dirs[:, 0], dirs[:, 1]) <= np.cos(np.pi / 4) + 1e-12
        np.testing.assert_allclose(A, grid[outside])
        extra = tuple((az * pa.D2R, 30 * pa.D2R) for az in (90, 180, 270))
        A, _ = pa.sidelobe_grid(*args, 0, 30 * pa.D2R, 75, extra)
        self.assertEqual(len(A), 0)
        args = (pa.lam, self.pos, 0, 30 * pa.D2R, [1] * 7, [])
        ref = pa.compute_weights(*args, 'LCMV', 75, extra)
        for mode in ('ISL', 'MINIMAX'):
            np.testing.assert_allclose(pa.compute_weights(*args, mode, 75, extra), ref)

if __name__ == '__main__':
    unittest.main()
