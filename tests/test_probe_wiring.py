import pathlib
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
OVERLAY = (ROOT / "native/runner/overlay.cmake").read_text(encoding="utf-8")


class ProbeWiringTests(unittest.TestCase):
    def test_guest_trace_probes_are_opt_in_by_default(self):
        for token in (
            "include(\"${REPO_ROOT}/native/runner/cmake/player_probe.cmake\")",
            "drakengard_prepare_player_probe(guest_sources)",
            "include(\"${REPO_ROOT}/native/runner/cmake/body_probe.cmake\")",
            "drakengard_prepare_body_probe(guest_sources)",
        ):
            self.assertEqual(OVERLAY.count(token), 1)
        self.assertIn(
            'option(DRAKENGARD_ENABLE_EE_TRACE_PROBES\n'
            '    "Inject opt-in EE actor and body trace probes (requires the verified local PAL inputs)" OFF)',
            OVERLAY,
        )
        self.assertIn(
            "if(DRAKENGARD_ENABLE_EE_TRACE_PROBES)\n"
            '        include("${REPO_ROOT}/native/runner/cmake/player_probe.cmake")\n'
            "        drakengard_prepare_player_probe(guest_sources)\n"
            "    endif()",
            OVERLAY,
        )
        self.assertIn(
            "if(DRAKENGARD_ENABLE_EE_TRACE_PROBES)\n"
            '        # Optional trace probes require the upstream Ghidra boundaries.\n'
            '        include("${REPO_ROOT}/native/runner/cmake/body_probe.cmake")\n'
            "        drakengard_prepare_body_probe(guest_sources)\n"
            "    endif()",
            OVERLAY,
        )

    def test_split_activation_and_caim_units_are_pinned(self):
        factory_probe = (
            ROOT / "native/runner/cmake/actor_factory_probe.cmake"
        ).read_text(encoding="utf-8")
        for token in (
            'name MATCHES "^fn_0018C34(0|4)_"',
            "set(points 18c340)",
            "set(points 18c43c 18c444 18c4e4)",
            "if(NOT matches EQUAL 2)",
            'name MATCHES "^fn_00(130818|130828|13F6A4)_"',
            "set(points 130818)",
            "set(points 130860 130920)",
            'name MATCHES "^fn_00(184EC0|18653C|179A40|179A44)_"',
            "set(receiver_points 179a40)",
            "set(receiver_points 179da8 179dc0 179de0 179df4)",
            "if(NOT activation_matches EQUAL 3)",
            "if(NOT hit_matches EQUAL 4)",
        ):
            with self.subTest(token=token):
                self.assertIn(token, factory_probe)


if __name__ == "__main__":
    unittest.main()
