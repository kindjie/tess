"use strict";

const byId = (id) => document.getElementById(id);
const motion = matchMedia("(prefers-reduced-motion: reduce)");
const run = byId("run");
const step = byId("step");
const pocket = byId("pocket");
const policy = byId("policy");
const summary = byId("summary");
const data = document.documentElement.dataset;
let timer = null;
let api;

const tiles = Array.from({ length: 9 }, (_, index) => {
  const tile = document.createElement("div");
  tile.dataset.label = index === 8 ? "Pocket" : String(index);
  if (index === 8) tile.id = "bay";
  byId("world").append(tile);
  return tile;
});

function label(tile) {
  return tile === 8 ? "the pocket" : "tile " + tile;
}

function stop() {
  clearInterval(timer);
  timer = null;
  run.textContent = "Run";
}

function showAgent(index, name) {
  const tile = api.tile(index);
  const goal = api.goal(index);
  const wanted = api.wanted(index);
  const token = document.createElement("div");
  token.className = "token " + name;
  const letter = document.createElement("span");
  letter.textContent = name.toUpperCase();
  token.append(letter);
  tiles[tile].append(token);

  let status = letter.textContent + " on " + label(tile) +
    " · goal " + goal + ". ";
  if (tile === goal) {
    status += "Arrived.";
  } else {
    tiles[wanted].classList.add("wanted", name);
    status += "Wants " + label(wanted) + ".";
    if (api.waited(index)) {
      status += " Waiting for " + (index === 0 ? "B" : "A") +
        (policy.value === "0" ? " to move. Swaps forbidden." :
          " to move. Swap threshold not yet met.");
    }
  }
  byId(name).textContent = status;
}

function draw(announce = false) {
  if (!api.valid()) {
    stop();
    step.disabled = run.disabled = true;
    summary.textContent = "The model failed its path or occupancy check.";
    byId("announcement").textContent = summary.textContent;
    return;
  }
  for (const tile of tiles) {
    tile.className = "tile";
    tile.replaceChildren();
  }
  byId("bay").classList.toggle("closed", !pocket.checked);
  showAgent(0, "a");
  showAgent(1, "b");
  data.step = String(api.tick());
  byId("tick").textContent = "Tick " + data.step;

  let message = "Both agents have a path.";
  if (api.arrived()) {
    message = "Both agents arrived.";
  } else if (api.exchanged()) {
    message = "A and B exchanged tiles.";
  } else if (api.waited(0) && api.waited(1)) {
    message = "Both paths exist. Neither agent could move.";
    if (api.finished()) message += " Still waiting at the 20-tick limit.";
  } else if (api.tile(1) === 8) {
    message = "B stepped into the pocket to let A pass.";
  } else if (api.denied()) {
    message = "Swap denied. B backed up.";
  } else if (api.tile(0) === api.goal(0)) {
    message = "A arrived. B is heading for tile 0.";
  }
  summary.textContent = message;
  if (api.finished()) stop();
  step.disabled = run.disabled = Boolean(api.finished());
  if (announce || api.finished()) {
    byId("announcement").textContent = [
      byId("tick"), summary, byId("a"), byId("b"),
    ].map((element) => element.textContent).join(" ");
  }
}

function reset() {
  stop();
  api.reset(Number(byId("movement").value), Number(pocket.checked),
    Number(policy.value));
  draw(true);
}

function advance() {
  api.step();
  draw(timer === null);
}

motion.addEventListener("change", () => {
  stop();
  run.hidden = motion.matches;
});

createTessCorridor().then((module) => {
  const bind = (name, result = "number", count = 0) =>
    module.cwrap("tess_corridor_" + name, result, Array(count).fill("number"));
  api = {
    reset: bind("reset", null, 3),
    step: bind("step", null),
    tick: bind("tick"),
    valid: bind("valid"),
    exchanged: bind("exchanged"),
    denied: bind("denied"),
    arrived: bind("arrived"),
    finished: bind("finished"),
    tile: bind("tile", "number", 1),
    goal: bind("goal", "number", 1),
    wanted: bind("wanted", "number", 1),
    waited: bind("waited", "number", 1),
  };
  byId("controls").addEventListener("change", reset);
  byId("reset").addEventListener("click", reset);
  step.addEventListener("click", () => {
    stop();
    advance();
  });
  run.addEventListener("click", () => {
    if (timer !== null) {
      stop();
      draw(true);
    } else {
      timer = setInterval(advance, 700);
      run.textContent = "Pause";
    }
  });
  run.hidden = motion.matches;
  byId("controls").disabled = byId("reset").disabled = false;
  reset();
  data.tessCorridor = "ready";
}).catch((error) => {
  summary.textContent = "The WebAssembly model could not start. " + error;
});
