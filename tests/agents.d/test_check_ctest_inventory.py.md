# test_check_ctest_inventory.py

- `tests/test_check_ctest_inventory.py`: pins the expected-versus-discovered
  CTest inventory check. A target counts only when a real test carries its
  `target:` label, name, or executable; `_NOT_BUILT` placeholders, targets
  that discover no cases, and an empty inventory fail; catalogue
  exemptions must each name a still-registered target; and the command
  line rejects malformed inventories and a missing expectation.
