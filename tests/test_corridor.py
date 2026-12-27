"""Wiring for the shared corridor example and its standalone demo."""

from pathlib import Path
import re


ROOT = Path(__file__).resolve().parents[1]


def read(path):
  return (ROOT / path).read_text(encoding="utf-8")


def test_shared_corridor_build():
  build = read("tools/build_web_demo.sh")
  cmake = read("examples/CMakeLists.txt")
  for name in ("corridor_model.cc", "corridor_wasm.cc"):
    assert f"web_corridor/{name}" in cmake
    assert f"web_corridor/{name}" in build
  assert "web_corridor/corridor_native.cc" in cmake
  assert "tess_web_corridor_self_check" in read("CMakeLists.txt")
  wasm = read("examples/web_corridor/corridor_wasm.cc")
  app = read("examples/web_corridor/site/app.js")
  exports = set(re.findall(r"tess_corridor_(\w+)\(", wasm))
  assert {"reset", "step", "wanted", "waited"} <= exports
  assert exports == set(re.findall(r'bind\("(\w+)"', app))
  assert "createTessCorridor" in build and "createTessCorridor" in app


def test_corridor_published_and_exercised():
  html = read("examples/web_corridor/site/index.html")
  for name in ("movement", "policy", "pocket", "step", "run", "reset"):
    assert f'id="{name}"' in html
  assert "tess-corridor.js" in html
  assert "demo/corridor/" in read("docs/examples.md")
  assert '"corridor": (' in read("tools/finalize_generated_pages.py")
  interactions = read("tools/test_web_demo_interactions.py")
  assert "corridor/?browser-test=1" in interactions
  assert "test_corridor(args.browser" in interactions
  assert "test -d docs/demo/corridor" in read(".github/workflows/pages.yml")
  assert "tests/test_corridor.py" in read(".github/workflows/ci.yml")
