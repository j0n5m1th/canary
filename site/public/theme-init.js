// Sets data-theme before first paint (a classic script in <head>: no flash). The visitor's saved choice wins;
// otherwise the system's, which is followed if it changes.
(function () {
  var root = document.documentElement;
  var saved = null;
  try { saved = localStorage.getItem("canary-theme"); } catch (e) { /* storage blocked: follow the system */ }
  if (saved === "light" || saved === "dark") { root.dataset.theme = saved; return; }
  var query = matchMedia("(prefers-color-scheme: light)");
  var apply = function () { root.dataset.theme = query.matches ? "light" : "dark"; };
  apply();
  query.addEventListener("change", function () { if (!root.dataset.chosen) apply(); });
})();
