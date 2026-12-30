(function () {
  var media = [], players = [], seen = {};
  var re = /(https?:)?\/\/[^\s"'<>\\()]+?\.(mp4|m4v|webm|flv|m3u8|mpg|avi|mov|mp3)(\?[^\s"'<>\\()]*)?(?![a-z0-9])/gi;

  function add(list, url) {
    url = url.replace(/&amp;/g, "&");
    if (url.indexOf("//") == 0) url = location.protocol + url;
    if (!/^https?:/i.test(url) || seen[url]) return;
    seen[url] = true;
    list.push(url);
  }

  function scan(doc) {
    // the page source, including comments and JSON with escaped slashes
    var html = doc.documentElement.innerHTML.replace(/\\\//g, "/").replace(/-->/g, " -->");
    var found = html.match(re) || [], i, j, tags, src;
    for (i = 0; i < found.length; i++) add(media, found[i]);
    var names = ["video", "source", "embed", "iframe"];
    for (i = 0; i < names.length; i++) {
      tags = doc.getElementsByTagName(names[i]);
      for (j = 0; j < tags.length; j++) {
        src = tags[j].getAttribute("src");
        if (!src) continue;
        if (names[i] == "iframe") {
          if (/player|embed|video/i.test(src)) add(players, src);
          try { scan(tags[j].contentDocument); } catch (e) {}
        } else {
          add(media, src);
        }
      }
    }
  }
  scan(document);

  var old = document.getElementById("rzFindVideo");
  if (old) old.parentNode.removeChild(old);
  var box = document.createElement("div");
  box.id = "rzFindVideo";
  box.setAttribute("style", "position:fixed;left:10px;right:10px;top:10px;max-height:70%;overflow:auto;" +
    "z-index:2147483647;background:#fff;color:#000;border:2px solid #000;padding:8px;font:13px sans-serif;text-align:left");

  function line(text) {
    var p = document.createElement("div");
    p.appendChild(document.createTextNode(text));
    box.appendChild(p);
    return p;
  }

  function links(title, list) {
    if (!list.length) return;
    line(title);
    for (var i = 0; i < list.length; i++) {
      var field = document.createElement("input");
      field.value = list[i];
      field.readOnly = true;
      field.setAttribute("style", "width:80%;margin:2px 6px 2px 0");
      field.onclick = function () { this.select(); };
      var a = document.createElement("a");
      a.href = list[i];
      a.appendChild(document.createTextNode("open"));
      var row = line("");
      row.appendChild(field);
      row.appendChild(a);
    }
  }

  var close = document.createElement("button");
  close.appendChild(document.createTextNode("Close"));
  close.onclick = function () { box.parentNode.removeChild(box); };
  box.appendChild(close);
  links("Video/audio files (click the field, Ctrl+C, then open the address in VLC):", media);
  links("Player pages (no direct file found here):", media.length ? [] : players);
  if (!media.length && !players.length) line("No video found on this page.");
  document.body.appendChild(box);
})();
