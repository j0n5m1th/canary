# Providers claim Wanted, not the Hub's getters

A Hub Provider that reads an on-demand topic claims Wanted for that topic's Demand group in the Provider layer: `read_topic()` and `claim()` in `src/systemcore_diag/systemcore_diag_providers.cpp` look the group up with `systemcore_diag_topic_group()` and then call the plain by-topic getter. The getters in `systemcore_diag_protocol.*` (`systemcore_diag_get_int`, `_double`, `_raw` and the rest) only read: they never claim, and nothing outside the Providers claims for a widget. A Provider does not name a group by hand, so it cannot name the wrong one.

The getters stay pure because not every reader is a widget. The hub log dump (`systemcore_diag_logging.cpp`) reads every topic with every getter, and the protocol tests and the fuzz target call them too. If the getters claimed, the log dump alone would make every Demand group Wanted and subscribe all of them, which is exactly the load ADR 0016 keeps off the Hub. "Wanted" means a widget on the screen asked, and only the Providers stand for widgets.

The cost is that the guarantee holds by convention inside one file: a new Provider that calls a bare getter for an on-demand topic claims nothing, and its widget stays at `--`. Two tests close that gap. `test_every_provider_claims_the_group_of_the_topics_it_reads` (`tests/netglue/test_hub_client.cpp`) runs every Provider against a Hub that has announced nothing and checks that exactly its group is subscribed, and `tests/scripts/test_provider_claims_listed.py` fails when a Provider is missing from that test.

## Considered options

- Claiming inside the getters, so no Provider could forget: rejected for the log dump and test readers above.
- A second set of claiming getters next to the pure ones: rejected because it doubles the getter interface to save one call per Provider read, and a Provider could still pick the wrong set.
- Hand-written `systemcore_diag_want_group()` calls per Provider, as before: rejected because a wrong group fails silently and the topic-to-group mapping already exists.
