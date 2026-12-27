# test_check_public_docs.py

- `tests/test_check_public_docs.py`: pytest coverage for the dependency-free,
  all-public-header Doxygen comment gate (`tools/check_public_docs.py`).
  Synthetic fixtures verify block and line comments across templates,
  overload-aware coverage, conditional-definition and redeclaration
  deduplication, actionable missing documentation and missing-file failures,
  and exclusion of `detail` symbols. Declarations are keyed by namespace
  path: an equal signature in another namespace needs its own comment,
  a reopened namespace shares one, a trailing `requires` clause is part
  of the key, and a fragment header takes the namespace and non-public
  scope of its include point, transitively. Inline namespaces in either
  spelling and a fragment reached from two namespaces fail as
  unsupported constructs.
  One test checks namespace-scope documentation across every installed
  API-bearing header in the manifest. Review member documentation manually.
