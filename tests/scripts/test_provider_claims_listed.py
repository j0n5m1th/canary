#!/usr/bin/env python3
"""Every Provider is covered by the demand-claim test.

tests/netglue/test_hub_client.cpp's test_every_provider_claims_the_group_of_the_topics_it_reads
walks a table of Providers (CASE_OUT / CASE_TEXT entries and the canivore one) and proves each
claims its own Demand group. This test fails when a systemcore_diag_provide_* function defined in
systemcore_diag_providers.cpp is not in that table, so a future Provider cannot be left out. (The
Providers of the HTTP status clients live in their own client files: hwmon_client.cpp,
wifi_ap_client.cpp, radio_client.cpp; each is tested with its client.)
"""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
PROVIDERS = REPO_ROOT / "src" / "systemcore_diag" / "systemcore_diag_providers.cpp"
CLIENT_TEST = REPO_ROOT / "tests" / "netglue" / "test_hub_client.cpp"


class ProviderClaimsListed(unittest.TestCase):
    def test_every_provider_is_in_the_claim_test(self):
        defined = set(re.findall(r"^bool systemcore_diag_provide_(\w+)\(", PROVIDERS.read_text(), re.M))
        self.assertGreater(len(defined), 30)
        # Only the case table counts: another test in the file may call a Provider without proving its claim.
        table = re.search(r"kCases\[\] = \{\n(.*?)\n  \};", CLIENT_TEST.read_text(), re.S)
        self.assertIsNotNone(table, "kCases table not found in test_hub_client.cpp")
        test_src = table.group(1)
        listed = set(re.findall(r"CASE_(?:OUT|TEXT)\((\w+),", test_src))
        listed |= set(re.findall(r"systemcore_diag_provide_(\w+)\(", test_src))
        missing = defined - listed
        self.assertFalse(
            missing,
            f"add these Providers to kCases in test_hub_client.cpp: {sorted(missing)}",
        )


if __name__ == "__main__":
    unittest.main()
