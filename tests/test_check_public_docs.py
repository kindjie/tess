"""Unit tests for tools/check_public_docs.py."""

from __future__ import annotations

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import check_public_docs as cpd  # noqa: E402


SYNTHETIC_HEADER = """
namespace tess {

/** A documented public type. */
struct Documented {};

/// A documented function.
template <typename Value>
[[nodiscard]] auto make_documented(Value value) -> Documented;

struct Missing {};

namespace detail {
struct Hidden {};
}  // namespace detail

}  // namespace tess
"""

OVERLOADED_HEADER = """
namespace tess {

/// Returns the integer widget.
template <typename Value>
[[nodiscard]] auto load_widget(Value value, int index) -> int;

template <typename Value>
[[nodiscard]] auto load_widget(Value value, double index) -> int;

}  // namespace tess
"""

CONDITIONAL_MACRO_HEADER = """
#if defined(TESS_WIDGETS_ENABLED)
/** Reports whether widget support was compiled in. */
#define TESS_WIDGETS_ACTIVE 1
#else
#define TESS_WIDGETS_ACTIVE 0
#endif
"""

REDECLARED_HEADER = """
namespace tess {

/// Loads a widget with an optional index.
auto load_widget(int index = 0) -> int;

auto load_widget(int index) -> int {
  return index;
}

}  // namespace tess
"""


def test_extract_doxygen_symbols_handles_blocks_lines_and_templates():
    assert cpd.extract_doxygen_symbols(SYNTHETIC_HEADER) == {
        "Documented",
        "make_documented",
    }


def test_check_headers_reports_only_undocumented_public_symbols(tmp_path):
    header = tmp_path / "include" / "tess" / "example.h"
    header.parent.mkdir(parents=True)
    header.write_text(SYNTHETIC_HEADER, encoding="utf-8")

    failures = cpd.check_headers(tmp_path, ["include/tess/example.h"])

    assert len(failures) == 1
    assert failures[0].endswith(
        ": public declaration 'Missing' lacks Doxygen documentation"
    )


def test_check_headers_reports_undocumented_overload(tmp_path):
    header = tmp_path / "include" / "tess" / "overloaded.h"
    header.parent.mkdir(parents=True)
    header.write_text(OVERLOADED_HEADER, encoding="utf-8")

    failures = cpd.check_headers(tmp_path, ["include/tess/overloaded.h"])

    assert len(failures) == 1
    assert failures[0].endswith(
        ": public declaration 'load_widget' lacks Doxygen documentation"
    )


def test_check_headers_deduplicates_conditional_macro_definitions(tmp_path):
    header = tmp_path / "include" / "tess" / "conditional.h"
    header.parent.mkdir(parents=True)
    header.write_text(CONDITIONAL_MACRO_HEADER, encoding="utf-8")

    assert cpd.check_headers(tmp_path, ["include/tess/conditional.h"]) == []


def test_check_headers_deduplicates_defaulted_redeclarations(tmp_path):
    header = tmp_path / "include" / "tess" / "redeclared.h"
    header.parent.mkdir(parents=True)
    header.write_text(REDECLARED_HEADER, encoding="utf-8")

    assert cpd.check_headers(tmp_path, ["include/tess/redeclared.h"]) == []


def test_check_headers_reports_missing_files(tmp_path):
    assert cpd.check_headers(tmp_path, ["include/tess/absent.h"]) == [
        "include/tess/absent.h: documentation-covered header not found"
    ]


def test_all_real_public_headers_have_doxygen_documentation():
    repo_root = Path(__file__).resolve().parents[1]
    assert cpd.check_headers(repo_root, cpd.DEFAULT_HEADERS) == []


CROSS_NAMESPACE_HEADER = """#pragma once

namespace tess::alpha {

/// Documented in one namespace.
auto shared(int n) -> int;

}  // namespace tess::alpha

namespace tess::beta {

auto shared(int n) -> int;

}  // namespace tess::beta
"""

REOPENED_NAMESPACE_HEADER = """#pragma once

namespace tess {
namespace alpha {

/// Documented at its first declaration.
auto shared(int n = 0) -> int;

}  // namespace alpha
}  // namespace tess

namespace tess::alpha {

auto shared(int n) -> int;

}  // namespace tess::alpha
"""


def test_same_signature_in_another_namespace_needs_its_own_docs(tmp_path):
    header = tmp_path / "include" / "tess" / "namespaces.h"
    header.parent.mkdir(parents=True)
    header.write_text(CROSS_NAMESPACE_HEADER, encoding="utf-8")

    failures = cpd.check_headers(tmp_path, ["include/tess/namespaces.h"])

    assert failures == [
        "include/tess/namespaces.h:12: public declaration 'shared' "
        "lacks Doxygen documentation"
    ]


def test_redeclaration_in_a_reopened_namespace_shares_docs(tmp_path):
    header = tmp_path / "include" / "tess" / "reopened.h"
    header.parent.mkdir(parents=True)
    header.write_text(REOPENED_NAMESPACE_HEADER, encoding="utf-8")

    declarations = cpd.extract_public_declarations(REOPENED_NAMESPACE_HEADER)

    assert {item.signature for item in declarations} == {
        "tess::alpha function shared(int n)"
    }
    assert cpd.check_headers(tmp_path, ["include/tess/reopened.h"]) == []


def test_fragment_inherits_the_namespace_of_its_include_point(tmp_path):
    root = tmp_path / "include" / "tess"
    (root / "detail").mkdir(parents=True)
    (root / "outer.h").write_text(
        "#pragma once\n\nnamespace tess {\n\n"
        "/// Documented at the public declaration.\n"
        "auto shared(int n) -> int;\n\n"
        "#include <tess/detail/inner.h>\n\n}  // namespace tess\n",
        encoding="utf-8",
    )
    (root / "detail" / "inner.h").write_text(
        "#pragma once\n\nauto shared(int n) -> int {\n  return n;\n}\n",
        encoding="utf-8",
    )
    headers = ["include/tess/outer.h", "include/tess/detail/inner.h"]

    assert cpd.check_headers(tmp_path, headers) == []
    assert cpd.check_headers(tmp_path, headers[::-1]) == []


def _write_tree(tmp_path, files):
    root = tmp_path / "include" / "tess"
    for name, text in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    return [f"include/tess/{name}" for name in files]


@pytest.mark.parametrize(
    "opening",
    ["inline namespace v1 {", "namespace tess::inline v1 {"],
)
def test_inline_namespaces_are_an_unsupported_construct(tmp_path, opening):
    headers = _write_tree(
        tmp_path,
        {
            "versioned.h": (
                "#pragma once\n\nnamespace tess {\n"
                f"{opening}\n\nauto f(int n) -> int;\n\n}}\n}}\n"
            )
        },
    )

    failures = cpd.check_headers(tmp_path, headers)

    assert len(failures) == 1
    assert "unsupported construct" in failures[0]
    assert "inline namespace" in failures[0]


def test_a_fragment_inside_a_detail_namespace_is_not_public(tmp_path):
    headers = _write_tree(
        tmp_path,
        {
            "outer.h": (
                "#pragma once\n\nnamespace tess::detail {\n"
                "#include <tess/detail/inner.h>\n}\n"
            ),
            "detail/inner.h": (
                "#pragma once\n\nstruct Helper {};\n"
                "auto helper(int n) -> int;\n"
            ),
        },
    )

    assert cpd.check_headers(tmp_path, headers) == []


def test_fragment_scope_is_inherited_transitively(tmp_path):
    # outer.h includes mid.h inside tess::a; mid.h includes leaf.h at
    # its top level, so leaf.h's declaration is tess::a's and shares the
    # documented outer declaration.
    headers = _write_tree(
        tmp_path,
        {
            "detail/leaf.h": "#pragma once\n\nauto f(int n) -> int;\n",
            "detail/mid.h": "#pragma once\n\n#include <tess/detail/leaf.h>\n",
            "outer.h": (
                "#pragma once\n\nnamespace tess::a {\n\n"
                "/// Documented.\nauto f(int n) -> int;\n\n"
                "#include <tess/detail/mid.h>\n}\n"
            ),
        },
    )

    assert cpd.check_headers(tmp_path, headers) == []
    assert cpd.check_headers(tmp_path, headers[::-1]) == []


def test_a_fragment_reached_from_two_namespaces_is_unsupported(tmp_path):
    headers = _write_tree(
        tmp_path,
        {
            "a.h": (
                "#pragma once\n\nnamespace tess::a {\n"
                "#include <tess/detail/shared.h>\n}\n"
            ),
            "b.h": (
                "#pragma once\n\nnamespace tess::b {\n"
                "/// Documented only here.\nauto f(int n) -> int;\n"
                "#include <tess/detail/shared.h>\n}\n"
            ),
            "detail/shared.h": "#pragma once\n\nauto f(int n) -> int;\n",
        },
    )

    failures = cpd.check_headers(tmp_path, headers)

    assert len(failures) == 1
    assert "include/tess/detail/shared.h" in failures[0]
    assert "unsupported construct" in failures[0]
    assert "tess::a" in failures[0] and "tess::b" in failures[0]


CONSTRAINED_OVERLOADS_HEADER = """#pragma once

namespace tess {

/// The integral overload.
template <class T>
auto pick(T value) -> int
  requires std::integral<T>;

template <class T>
auto pick(T value) -> int
  requires std::floating_point<T>;

}  // namespace tess
"""


def test_a_trailing_requires_clause_distinguishes_overloads(tmp_path):
    headers = _write_tree(
        tmp_path, {"constrained.h": CONSTRAINED_OVERLOADS_HEADER}
    )

    failures = cpd.check_headers(tmp_path, headers)

    assert failures == [
        "include/tess/constrained.h:11: public declaration 'pick' lacks "
        "Doxygen documentation"
    ]
