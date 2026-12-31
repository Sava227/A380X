"""The ATC mailbox's touch area: right place, right UVs, nothing else changed."""
import unittest
from build_cockpit_controls import build_mfd_screens_obj
from sd_cockpit_device import SD_DEVICE, augment_screen
from sd_mailbox_touch import MARKER, TOP, augment, corners
from validate_aircraft import cockpit_device_attributes, cockpit_device_quads


class MailboxTouch(unittest.TestCase):
    def setUp(self):
        self.old = build_mfd_screens_obj()
        self.new = augment(self.old)

    def test_quad(self):
        self.assertEqual(cockpit_device_quads(self.new, True)[SD_DEVICE], [(0., 0., 1., TOP)])
        self.assertEqual(cockpit_device_attributes(self.new)[SD_DEVICE], {('1', '18', '1')})
        self.assertEqual(self.new.count(MARKER), 1)
        self.assertEqual(augment(self.new), self.new)

    def test_in_front_of_the_visible_screen(self):
        def points(text):
            return [tuple(map(float, l.split()[1:9])) for l in text.splitlines() if l.startswith('VT\t')][-4:]
        normal, _, _ = corners()
        screen, touch = points(augment_screen(self.old)), points(self.new)
        for a, b in ((screen[0], touch[0]), (screen[3], touch[3])):          # the two lower corners
            away = sum((b[i] - a[i]) * normal[i] for i in range(3))
            self.assertAlmostEqual(away, .001, 5)
            self.assertAlmostEqual(sum((b[i] - a[i]) ** 2 for i in range(3)) ** .5, .001, 5)
        for a, b, c in ((screen[0], screen[1], touch[1]), (screen[3], screen[2], touch[2])):   # a quarter of the way up
            for i in range(3):
                self.assertAlmostEqual(c[i], a[i] + (b[i] - a[i]) * TOP + normal[i] * .001, 5)
            self.assertAlmostEqual(c[7], TOP, 6)

    def test_everything_else_stays(self):
        new = self.new.splitlines()
        self.assertEqual([l for l in self.old.splitlines() if not l.startswith('POINT_COUNTS')],
                         [l for l in new if l in set(self.old.splitlines())][:len(self.old.splitlines()) - 1])


if __name__ == '__main__':
    unittest.main()
