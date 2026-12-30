"""Each game version offers only its own events, in the order of their days."""
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import o2n_profile  # noqa: E402

PROFILE = str(ROOT / "games/pokopia")


def events(version):
    """[(first day, label)] as the console's game.ini gets them."""
    values = [line.split("=", 1)[1].split(None, 2) for _where, line in o2n_profile.lines(PROFILE, version)
              if line.split("=", 1)[0].strip() == "event"]
    return [(first, label) for first, _last, label in values]


class ProfileEvents(unittest.TestCase):
    def test_the_newer_events_are_only_in_300(self):
        old, new = events(655360), events(720896)
        self.assertFalse([label for _day, label in old if "Delibird" in label or "Swirlix" in label])
        self.assertEqual([label for _day, label in new if "Delibird" in label],
                         ["Delibird's Gift Swap", "Delibird's Gift Swap Part 2"])
        self.assertEqual(new[:len(old)], old)
        self.assertEqual(len(new), len(old) + 7)
        self.assertIn(("2027-01-17", "Zorua's Hide-and-Sneak Contest (2nd run)"), new)
        self.assertIn(("2027-01-31", "Swirlix's Sweet Heart Swap"), new)

    def test_they_are_in_the_order_of_their_days(self):
        days = [day for day, _label in events(720896)]
        self.assertEqual(days, sorted(days))


if __name__ == "__main__":
    unittest.main()
