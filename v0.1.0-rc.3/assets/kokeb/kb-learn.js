/* Kokeb Labs learning components: a step-through tour, a filterable explorer and a filter for tables and lists.
 *
 * Each component starts as plain HTML that reads in full without this script (all steps, all items, the whole
 * table); the script only adds controls. Material's instant navigation swaps pages without a reload, so set-up runs
 * on every page through `document$` when it exists, and once on load otherwise. Nothing is sent anywhere.
 *
 *   .kb-tour       steps (.kb-tour__step[data-layer]) shown one at a time, with an optional linked .kb-stack
 *   .kb-explorer   items (.kb-explorer__item[data-tags]) filtered by facet buttons and a search box
 *   .kb-filter     a table's rows or a definition list's terms filtered by a search box (and column chips)
 */
(function () {
  "use strict";

  var uid = 0;
  function nextId(prefix) { uid += 1; return prefix + "-" + uid; }

  function el(tag, attrs, text) {
    var node = document.createElement(tag);
    if (attrs) {
      Object.keys(attrs).forEach(function (k) {
        if (k === "class") { node.className = attrs[k]; } else { node.setAttribute(k, attrs[k]); }
      });
    }
    if (text !== undefined) { node.textContent = text; }
    return node;
  }

  function norm(s) {
    return (s || "").toLowerCase().normalize("NFKD").replace(/[\u0300-\u036f]/g, "").replace(/\s+/g, " ").trim();
  }

  function matchesQuery(text, query) {
    if (!query) { return true; }
    var words = query.split(" ");
    for (var i = 0; i < words.length; i++) {
      if (text.indexOf(words[i]) === -1) { return false; }
    }
    return true;
  }

  function searchBox(labelText, placeholder) {
    var id = nextId("kb-search");
    var wrap = el("div", { "class": "kb-search" });
    var label = el("label", { "for": id, "class": "kb-search__label" }, labelText);
    var input = el("input", { type: "search", id: id, "class": "kb-search__input", placeholder: placeholder,
                              autocomplete: "off", spellcheck: "false" });
    wrap.appendChild(label);
    wrap.appendChild(input);
    return { wrap: wrap, input: input };
  }

  function chipButton(text, pressed) {
    var b = el("button", { type: "button", "class": "kb-chipbtn", "aria-pressed": pressed ? "true" : "false" }, text);
    return b;
  }

  /* ------------------------------------------------------------------ tour */

  /* A step names the layer it is about in data-layer; a step between two layers names both, space separated. */
  function layersOf(step) { return (step.dataset.layer || "").split(/\s+/).filter(Boolean); }

  function setupTour(tour) {
    if (tour.dataset.kbReady) { return; }
    tour.dataset.kbReady = "1";
    var steps = Array.prototype.slice.call(tour.querySelectorAll(":scope > .kb-tour__step"));
    if (steps.length < 2) { return; }
    var stack = tour.dataset.stack ? document.getElementById(tour.dataset.stack) : null;
    var layers = stack ? Array.prototype.slice.call(stack.querySelectorAll("[data-layer]")) : [];
    var current = 0;
    var showAll = false;

    tour.classList.add("kb-tour--live");
    var bar = el("div", { "class": "kb-tour__bar" });
    var prev = el("button", { type: "button", "class": "md-button kb-tour__prev" }, "Previous");
    var next = el("button", { type: "button", "class": "md-button md-button--primary kb-tour__next" }, "Next");
    var count = el("p", { "class": "kb-tour__count", "aria-live": "polite" });
    var all = el("button", { type: "button", "class": "kb-tour__all", "aria-pressed": "false" }, "Show all steps");
    var progress = el("div", { "class": "kb-tour__progress", "aria-hidden": "true" });
    var fill = el("span");
    progress.appendChild(fill);
    bar.appendChild(prev);
    bar.appendChild(count);
    bar.appendChild(next);
    tour.insertBefore(progress, steps[0]);
    tour.appendChild(bar);
    tour.appendChild(all);

    steps.forEach(function (s, i) {
      s.setAttribute("role", "group");
      s.setAttribute("aria-label", "Step " + (i + 1) + " of " + steps.length);
      s.setAttribute("data-step", String(i + 1));  /* hidden steps skip the CSS counter, so number them here */
      if (!s.id) { s.id = nextId("kb-step"); }
    });

    layers.forEach(function (layer) {
      var target = -1;
      steps.forEach(function (s, i) {
        if (target < 0 && layersOf(s).indexOf(layer.dataset.layer) !== -1) { target = i; }
      });
      if (target < 0) { return; }
      var btn = el("button", { type: "button", "class": "kb-stack__btn" });
      while (layer.firstChild) { btn.appendChild(layer.firstChild); }
      layer.appendChild(btn);
      btn.addEventListener("click", function () {
        showAll = false;
        go(target, true);
      });
    });

    function render(focus) {
      steps.forEach(function (s, i) { s.hidden = !showAll && i !== current; });
      prev.disabled = current === 0;
      next.disabled = current === steps.length - 1;
      prev.hidden = next.hidden = showAll;
      count.textContent = showAll ? "All " + steps.length + " steps" : "Step " + (current + 1) + " of " + steps.length;
      fill.style.width = ((current + 1) / steps.length * 100) + "%";
      progress.hidden = showAll;
      all.setAttribute("aria-pressed", showAll ? "true" : "false");
      all.textContent = showAll ? "One step at a time" : "Show all steps";
      var active = layersOf(steps[current]);
      layers.forEach(function (layer) {
        var on = !showAll && active.indexOf(layer.dataset.layer) !== -1;
        layer.classList.toggle("is-active", on);
        var b = layer.querySelector(".kb-stack__btn");
        if (b) {
          if (on) { b.setAttribute("aria-current", "step"); } else { b.removeAttribute("aria-current"); }
        }
      });
      if (focus && !showAll) {
        var h = steps[current].querySelector("h3, h4, strong") || steps[current];
        if (!h.hasAttribute("tabindex")) { h.setAttribute("tabindex", "-1"); }
        h.focus({ preventScroll: true });
        var top = tour.getBoundingClientRect().top;
        if (top < 0 || top > window.innerHeight * 0.6) {
          tour.scrollIntoView({ block: "start", behavior: matchMedia("(prefers-reduced-motion: reduce)").matches ? "auto" : "smooth" });
        }
      }
    }
    function go(i, focus) { current = Math.max(0, Math.min(steps.length - 1, i)); render(focus); }

    prev.addEventListener("click", function () { go(current - 1, true); });
    next.addEventListener("click", function () { go(current + 1, true); });
    all.addEventListener("click", function () { showAll = !showAll; render(false); });
    tour.addEventListener("keydown", function (e) {
      if (showAll || e.target.tagName === "INPUT") { return; }
      if (e.key === "ArrowRight") { go(current + 1, true); e.preventDefault(); }
      if (e.key === "ArrowLeft") { go(current - 1, true); e.preventDefault(); }
    });
    window.addEventListener("beforeprint", function () { steps.forEach(function (s) { s.hidden = false; }); });
    window.addEventListener("afterprint", function () { render(false); });
    render(false);
  }

  /* ------------------------------------------------------------------ explorer */

  function setupExplorer(box) {
    if (box.dataset.kbReady) { return; }
    box.dataset.kbReady = "1";
    var items = Array.prototype.slice.call(box.querySelectorAll(".kb-explorer__item"));
    var groups = Array.prototype.slice.call(box.querySelectorAll(".kb-explorer__group"));
    if (!items.length) { return; }
    var facets = [];
    try { facets = JSON.parse(box.dataset.facets || "[]"); } catch (e) { facets = []; }
    items.forEach(function (it) {
      it._kbTags = (it.dataset.tags || "").split(/\s+/).filter(Boolean);
      it._kbText = norm(it.textContent + " " + it._kbTags.join(" "));
    });

    var tools = el("div", { "class": "kb-explorer__tools" });
    var search = searchBox("Search", "a chip, a tool, a word");
    tools.appendChild(search.wrap);
    var chosen = {};
    facets.forEach(function (facet) {
      chosen[facet.key] = null;
      var row = el("div", { "class": "kb-chiprow", role: "group", "aria-label": facet.label });
      row.appendChild(el("span", { "class": "kb-chiprow__label", "aria-hidden": "true" }, facet.label));
      var any = chipButton("All", true);
      row.appendChild(any);
      var buttons = [any];
      facet.values.forEach(function (v) {
        var b = chipButton(v.label, false);
        b.dataset.value = facet.key + ":" + v.value;
        row.appendChild(b);
        buttons.push(b);
      });
      buttons.forEach(function (b) {
        b.addEventListener("click", function () {
          chosen[facet.key] = b.dataset.value || null;
          buttons.forEach(function (o) { o.setAttribute("aria-pressed", o === b ? "true" : "false"); });
          apply();
        });
      });
      tools.appendChild(row);
    });
    var status = el("p", { "class": "kb-explorer__status", role: "status" });
    var clear = el("button", { type: "button", "class": "kb-explorer__clear" }, "Clear filters");
    var empty = el("p", { "class": "kb-explorer__empty", hidden: "" }, "Nothing matches. Try fewer words or another filter.");
    tools.appendChild(status);
    box.insertBefore(tools, box.firstChild);
    box.appendChild(empty);
    status.appendChild(document.createTextNode(""));
    status.after(clear);

    function apply() {
      var q = norm(search.input.value);
      var shown = 0;
      items.forEach(function (it) {
        var ok = matchesQuery(it._kbText, q);
        Object.keys(chosen).forEach(function (k) { if (ok && chosen[k] && it._kbTags.indexOf(chosen[k]) === -1) { ok = false; } });
        it.hidden = !ok;
        if (ok) { shown += 1; }
      });
      groups.forEach(function (g) { g.hidden = !g.querySelector(".kb-explorer__item:not([hidden])"); });
      var filtered = q || Object.keys(chosen).some(function (k) { return chosen[k]; });
      status.firstChild.textContent = filtered ? "Showing " + shown + " of " + items.length : items.length + " in all";
      clear.hidden = !filtered;
      empty.hidden = shown !== 0;
    }
    clear.addEventListener("click", function () {
      search.input.value = "";
      Object.keys(chosen).forEach(function (k) { chosen[k] = null; });
      box.querySelectorAll(".kb-chiprow").forEach(function (row) {
        row.querySelectorAll(".kb-chipbtn").forEach(function (b, i) { b.setAttribute("aria-pressed", i === 0 ? "true" : "false"); });
      });
      apply();
      search.input.focus();
    });
    search.input.addEventListener("input", apply);
    apply();
  }

  /* ------------------------------------------------------------------ filter (tables, definition lists) */

  function setupFilter(box) {
    if (box.dataset.kbReady) { return; }
    box.dataset.kbReady = "1";
    var table = box.querySelector("table");
    var dl = box.querySelector("dl");
    var entries = [];
    var col = -1;
    if (table) {
      var heads = Array.prototype.slice.call(table.querySelectorAll("thead th"));
      if (box.dataset.column) {
        heads.forEach(function (th, i) { if (norm(th.textContent) === norm(box.dataset.column)) { col = i; } });
      }
      Array.prototype.slice.call(table.querySelectorAll("tbody tr")).forEach(function (tr) {
        var cell = col >= 0 && tr.children[col] ? tr.children[col].textContent : "";
        entries.push({ nodes: [tr], text: norm(tr.textContent),
                       values: cell.split(/,| and /).map(function (v) { return v.trim(); }).filter(Boolean) });
      });
    } else if (dl) {
      var cur = null;
      Array.prototype.slice.call(dl.children).forEach(function (n) {
        if (n.tagName === "DT") { cur = { nodes: [n], text: "", values: [] }; entries.push(cur); }
        if (cur) { if (n.tagName === "DD") { cur.nodes.push(n); } }
      });
      entries.forEach(function (e) { e.text = norm(e.nodes.map(function (n) { return n.textContent; }).join(" ")); });
    }
    if (!entries.length) { return; }

    var tools = el("div", { "class": "kb-explorer__tools kb-filter__tools" });
    var search = searchBox(box.dataset.label || "Filter", box.dataset.placeholder || "type to filter");
    tools.appendChild(search.wrap);
    var chosen = null;
    if (col >= 0) {
      var values = [];
      entries.forEach(function (e) { e.values.forEach(function (v) { if (values.indexOf(v) === -1) { values.push(v); } }); });
      values.sort();
      var row = el("div", { "class": "kb-chiprow", role: "group", "aria-label": box.dataset.column });
      row.appendChild(el("span", { "class": "kb-chiprow__label", "aria-hidden": "true" }, box.dataset.column));
      var buttons = [chipButton("All", true)];
      values.forEach(function (v) { var b = chipButton(v, false); b.dataset.value = v; buttons.push(b); });
      buttons.forEach(function (b) {
        row.appendChild(b);
        b.addEventListener("click", function () {
          chosen = b.dataset.value || null;
          buttons.forEach(function (o) { o.setAttribute("aria-pressed", o === b ? "true" : "false"); });
          apply();
        });
      });
      tools.appendChild(row);
    }
    var status = el("p", { "class": "kb-explorer__status", role: "status" });
    tools.appendChild(status);
    box.insertBefore(tools, box.firstChild);

    function apply() {
      var q = norm(search.input.value);
      var shown = 0;
      entries.forEach(function (e) {
        var ok = matchesQuery(e.text, q) && (!chosen || e.values.indexOf(chosen) !== -1);
        e.nodes.forEach(function (n) { n.hidden = !ok; });
        if (ok) { shown += 1; }
      });
      status.textContent = (q || chosen) ? "Showing " + shown + " of " + entries.length : entries.length + " in all";
    }
    search.input.addEventListener("input", apply);
    apply();
  }

  function init() {
    document.querySelectorAll(".kb-tour").forEach(setupTour);
    document.querySelectorAll(".kb-explorer").forEach(setupExplorer);
    document.querySelectorAll(".kb-filter").forEach(setupFilter);
  }

  if (window.document$ && typeof window.document$.subscribe === "function") {
    window.document$.subscribe(init);
  } else if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();
