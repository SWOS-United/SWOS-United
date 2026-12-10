/* World 2026-27 database browser (scripts/world_browser/build.py writes the data beside it).
 * The game's own arithmetic, ported from the C so the site shows what the game shows:
 *   values and stars   teams.c GetDisplayedPlayerValue (table path), InitPlayerValueDisplayStruct
 *   three best skills  play_match_menu.c FormTopSkillsString, player_data.c's rotation tables
 *   pitch names        play_match_menu.c SetPlayerSurnamesOnSidePitch, player_data.c's positions
 *   surnames           player_sprites.c ExtractSurname */
(function () {
  'use strict';
  var WB = window.WB;
  var IX = WB.index;
  var app = document.getElementById('app');

  // ---- the game's tables --------------------------------------------------------------------
  var AVG_TEAM_VALUES = [5, 5, 6, 8, 10, 13, 15, 17, 20, 21, 23, 25, 26, 28, 30, 32, 34, 35, 37, 38, 39, 40,
    41, 42, 43, 44, 45, 47, 48, 49, 51, 53, 54, 56, 57, 58, 59, 61, 62, 63, 65, 66, 67, 68, 69, 70, 71, 73, 76, 76];
  var VALUE_BASES = [0, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100, 110, 120,
    130, 140, 150, 160, 170, 180, 190, 200, 225, 250, 275, 300, 350, 400, 450, 500, 550, 600, 650, 700, 750, 800,
    850, 900, 950, 1000, 1100, 1200, 1300, 1400, 1500, 1600, 1700, 1800, 1900, 2000, 2250, 2500, 2750, 3000, 3500,
    4000, 4500, 5000, 6000, 7000, 8000, 9000, 10000, 11000, 12000, 13000, 14000, 15000, 16000, 17000, 18000,
    19000, 20000, 21000, 22000, 23000, 24000, 25000, 26000, 27000, 28000, 29000, 30000];
  var POS = ['G', 'RB', 'LB', 'D', 'RW', 'LW', 'M', 'A'];
  var SKILLS = ['PA', 'VE', 'HE', 'TA', 'CO', 'SP', 'FI'];
  var SKILL_NAMES = ['PASSING', 'VELOCITY', 'HEADING', 'TACKLING', 'CONTROL', 'SPEED', 'FINISHING'];
  var TOP_LETTERS = 'TSPVHCFSTPVHCFTSPVHCFSTPVHCFTHPSVCFHTPSVCFCSPTHFVSCPTHFVCSPTHFVSCPTHFVPTCHVSFTPCHVSFHFSVCPTFHSVCPT';
  var ROT_EVEN = [[16, 24, 4, 8, 12, 20, 28], [16, 24, 4, 8, 12, 20, 28], [12, 16, 4, 24, 8, 20, 28],
    [20, 24, 4, 16, 12, 28, 8], [20, 24, 4, 16, 12, 28, 8], [4, 16, 20, 12, 8, 24, 28], [12, 28, 24, 8, 20, 4, 16]];
  var ROT_ODD = [[24, 16, 4, 8, 12, 20, 28], [24, 16, 4, 8, 12, 20, 28], [16, 12, 4, 24, 8, 20, 28],
    [24, 20, 4, 16, 12, 28, 8], [24, 20, 4, 16, 12, 28, 8], [16, 4, 20, 12, 8, 24, 28], [28, 12, 24, 8, 20, 4, 16]];
  var ROT_SKILL = { 4: 0, 8: 1, 12: 2, 16: 3, 20: 4, 24: 5, 28: 6 };   // rotation -> PA VE HE TA CO SP FI
  var TACTICS = ['4-4-2', '5-4-1', '4-5-1', '5-3-2', '3-5-2', '4-3-3', '4-2-4', '3-4-3', 'SWEEP', '5-2-3', 'ATTACK', 'DEFEND'];
  var SIDE_PITCH = [
    [0x42, 0x6, 0, 0x3, 0x23, 0x8000, 0x3F, 0x19, 0x4000, 0x45, 0x19, 0x8000, 0x81, 0x23, 0x4000, 0x3, 0x4B, 0x8000, 0x42, 0x37, 0, 0x42, 0x41, 0, 0x81, 0x4B, 0x4000, 0x3F, 0x64, 0x4000, 0x45, 0x64, 0x8000],
    [0x42, 0x6, 0, 0x3, 0x28, 0x8000, 0x42, 0x14, 0, 0x45, 0x1E, 0x8000, 0x81, 0x28, 0x4000, 0x3F, 0x41, 0x4000, 0x3F, 0x1E, 0x4000, 0x42, 0x37, 0, 0x45, 0x41, 0x8000, 0x42, 0x4B, 0, 0x42, 0x64, 0],
    [0x42, 0x6, 0, 0x3, 0x23, 0x8000, 0x3F, 0x19, 0x4000, 0x45, 0x19, 0x8000, 0x81, 0x23, 0x4000, 0x3, 0x4B, 0x8000, 0x42, 0x37, 0, 0x45, 0x41, 0x8000, 0x81, 0x4B, 0x4000, 0x3F, 0x41, 0x4000, 0x42, 0x64, 0],
    [0x42, 0x6, 0, 0x3, 0x28, 0x8000, 0x42, 0x14, 0, 0x45, 0x1E, 0x8000, 0x81, 0x28, 0x4000, 0x3, 0x3C, 0x8000, 0x3F, 0x1E, 0x4000, 0x42, 0x46, 0, 0x81, 0x3C, 0x4000, 0x3F, 0x64, 0x4000, 0x45, 0x64, 0x8000],
    [0x42, 0x6, 0, 0x3F, 0x23, 0x4000, 0x42, 0x19, 0, 0x45, 0x37, 0x8000, 0x45, 0x23, 0x8000, 0x3, 0x41, 0x8000, 0x3F, 0x37, 0x4000, 0x42, 0x4B, 0, 0x81, 0x41, 0x4000, 0x3F, 0x64, 0x4000, 0x45, 0x64, 0x8000],
    [0x42, 0x6, 0, 0x3, 0x23, 0x8000, 0x3F, 0x19, 0x4000, 0x45, 0x19, 0x8000, 0x81, 0x23, 0x4000, 0x3, 0x46, 0x8000, 0x42, 0x3C, 0, 0x45, 0x5F, 0x8000, 0x81, 0x46, 0x4000, 0x3F, 0x5F, 0x4000, 0x42, 0x69, 0],
    [0x42, 0x6, 0, 0x3, 0x23, 0x8000, 0x3F, 0x19, 0x4000, 0x45, 0x19, 0x8000, 0x81, 0x23, 0x4000, 0x3, 0x5A, 0x8000, 0x3F, 0x3C, 0x4000, 0x45, 0x3C, 0x8000, 0x81, 0x5A, 0x4000, 0x42, 0x64, 0, 0x42, 0x6E, 0],
    [0x42, 0x6, 0, 0x3F, 0x23, 0x4000, 0x42, 0x19, 0, 0x42, 0x37, 0, 0x45, 0x23, 0x8000, 0x3, 0x4B, 0x8000, 0x42, 0x41, 0, 0x45, 0x5F, 0x8000, 0x81, 0x4B, 0x4000, 0x3F, 0x5F, 0x4000, 0x42, 0x69, 0],
    [0x42, 0x6, 0, 0x3, 0x28, 0x8000, 0x42, 0x14, 0, 0x42, 0x1E, 0, 0x81, 0x28, 0x4000, 0x3, 0x4B, 0x8000, 0x42, 0x37, 0, 0x42, 0x41, 0, 0x81, 0x4B, 0x4000, 0x3F, 0x64, 0x4000, 0x45, 0x64, 0x8000],
    [0x42, 0x6, 0, 0x3, 0x28, 0x8000, 0x42, 0x14, 0, 0x45, 0x1E, 0x8000, 0x81, 0x28, 0x4000, 0x3, 0x5F, 0x8000, 0x3F, 0x1E, 0x4000, 0x45, 0x3C, 0x8000, 0x81, 0x5F, 0x4000, 0x3F, 0x3C, 0x4000, 0x42, 0x69, 0],
    [0x42, 0x6, 0, 0x3F, 0x23, 0x4000, 0x42, 0x19, 0, 0x3F, 0x3C, 0x4000, 0x45, 0x23, 0x8000, 0x3, 0x64, 0x8000, 0x45, 0x3C, 0x8000, 0x42, 0x5A, 0, 0x81, 0x64, 0x4000, 0x3F, 0x6E, 0x4000, 0x45, 0x6E, 0x8000],
    [0x42, 0x6, 0, 0x3F, 0x1E, 0x4000, 0x3F, 0x14, 0x4000, 0x45, 0x14, 0x8000, 0x45, 0x1E, 0x8000, 0x3, 0x28, 0x8000, 0x3F, 0x3C, 0x4000, 0x45, 0x3C, 0x8000, 0x81, 0x28, 0x4000, 0x42, 0x46, 0, 0x42, 0x64, 0]
  ];

  // A player row: [name, nationality, shirt, position, face, PA, VE, HE, TA, CO, SP, FI, price]
  function displayedValue(price) {          // 1..80
    var v = price < 0 || price >= AVG_TEAM_VALUES.length ? 1 : AVG_TEAM_VALUES[price];
    return Math.max(1, Math.min(80, v));
  }
  function valueK(price) { return VALUE_BASES[displayedValue(price)]; }
  function starFrame(price) { return (displayedValue(price) - 1) >> 3; }   // 0..9: half stars - 1
  function fmtK(k) {
    if (k < 1000) return Math.round(k) + 'K';
    var m = (k / 1000).toFixed(2).replace(/0+$/, '').replace(/\.$/, '');
    return m + 'M';
  }
  function topSkills(name, pos, sk, price) {
    if (!pos) return '';
    var g = pos - 1;
    var odd = (price ^ (name.charCodeAt(0) || 0) ^ (name.charCodeAt(1) || 0)) & 1;
    var letters = TOP_LETTERS.substr(g * 14 + (odd ? 7 : 0), 7);
    var rot = (odd ? ROT_ODD : ROT_EVEN)[g];
    var best = [-1, -1, -1], let_ = ['', '', ''];
    for (var i = 0; i < 7; i++) {
      var v = sk[ROT_SKILL[rot[i]]];
      if (v > best[0]) { best = [v, best[0], best[1]]; let_ = [letters[i], let_[0], let_[1]]; }
      else if (v > best[1]) { best = [best[0], v, best[1]]; let_ = [let_[0], letters[i], let_[1]]; }
      else if (v > best[2]) { best[2] = v; let_[2] = letters[i]; }
    }
    return let_.join('');
  }
  // ExtractSurname: mode 1 "F. SURNAME", -1 the rest after the first name, 0 whole if it fits.
  function extractSurname(name, maxLen, mode) {
    var s = name.replace(/^ +/, '').replace(/ +$/, '');
    if (!s) return '';
    if (mode === 0 && name.length <= maxLen) return name;
    var sp = s.indexOf(' ');
    var first = sp < 0 ? s : s.substr(0, sp);
    var rest = sp < 0 ? null : s.substr(sp + 1);
    var out = '', src;
    if (rest === null) src = s;
    else if (mode < 0) src = rest;
    else if (mode === 0 && first.length + rest.length + 1 <= maxLen) return first + ' ' + rest;
    else { out = s[0] + '. '; src = rest; }
    var count = out.length;
    for (var i = 0; i < src.length; i++) {
      out += src[i];
      if (i + 1 >= src.length) break;
      count++;
      if (count === maxLen) { out = out.slice(0, -1) + '.'; break; }
    }
    return out;
  }

  // ---- little drawings ----------------------------------------------------------------------
  var FACE = ['..HHHH..', '.HHHHHH.', '.HSSSSH.', '.SESSES.', '.SSSSSS.', '..SSSS..', '..SMMS..', '...SS...'];
  var FACE_COL = [['#f0b088', '#5a3010'], ['#f0b088', '#e06010'], ['#7a4020', '#101010'], ['#7a4020', '#f0d020']];
  function faceSvg(face) {
    var c = FACE_COL[face] || FACE_COL[0], r = '';
    for (var y = 0; y < 8; y++) for (var x = 0; x < 8; x++) {
      var ch = FACE[y][x], col = ch === 'H' ? c[1] : ch === 'S' ? c[0] : ch === 'E' ? '#000' : ch === 'M' ? '#a03020' : null;
      if (col) r += '<rect x="' + x + '" y="' + y + '" width="1.02" height="1.02" fill="' + col + '"/>';
    }
    return '<svg viewBox="0 0 8 8" shape-rendering="crispEdges">' + r + '</svg>';
  }
  // The game's menu art (build.py: the game's SWOS_DUMP_KITS dump), drawn in its own palette.
  var ART = WB.art;
  function spriteCanvas(spr, colourOf, scale) {
    var c = document.createElement('canvas');
    c.width = spr.w * scale; c.height = spr.h * scale;
    var g = c.getContext('2d');
    for (var y = 0; y < spr.h; y++) for (var x = 0; x < spr.w; x++) {
      var v = spr.px[y * spr.w + x];
      if (!v) continue;                     // colour 0 is not drawn
      g.fillStyle = colourOf(v);
      g.fillRect(x * scale, y * scale, scale, scale);
    }
    return c;
  }
  var faceUrls = [];
  function faceImg(face) {
    if (!ART || !ART.faces || !ART.faces[face & 3]) return faceSvg(face);
    var f = face & 3;
    if (!faceUrls[f]) faceUrls[f] = spriteCanvas(ART.faces[f], function (v) { return ART.pal[v]; }, 1).toDataURL();
    return '<img src="' + faceUrls[f] + '" alt="">';
  }
  // A kit colour byte as the game draws it (kit_sheet.py's Art.colour): its own colour, else its base's.
  function kitColour(b) {
    if (ART.kitcol[b]) return ART.kitcol[b];
    var base = b & 15;
    return ART.kitcol[base < 10 ? base : 0] || '#ff00ff';
  }
  // A kit [type, stripes, basic, shorts, socks]: the shirt's eight regions coloured by its type
  // (_shirtsIndexTable / _shirtTypesTable, as EDIT TEAM), shorts and socks in colour 11.
  function kitParts(k) {
    var base = (k[0] & 15) <= 3 ? k[0] & 15 : 0, shirt = {};
    for (var i = 0; i < 8; i++)
      shirt[ART.index[i] >> 1] = ART.types[base * 8 + i] === 2 ? kitColour(k[2]) : kitColour(k[1]);
    function through(table) { return function (v) { return table[v] || ART.pal[v]; }; }
    return [spriteCanvas(ART.shirt, through(shirt), 1), spriteCanvas(ART.shorts, through({ 11: kitColour(k[3]) }), 1),
            spriteCanvas(ART.socks, through({ 11: kitColour(k[4]) }), 1)];
  }
  function kitsHtml(t) {
    if (!ART || !ART.shirt || !t.kits) return '';
    var h = '<div class="kits">';
    ['FIRST KIT', 'SECOND KIT'].forEach(function (lbl, n) {
      h += '<div class="kitcol"><div class="kitlbl">' + lbl + '</div>' +
        '<div class="kb shirt" data-kit="' + n + '-0"></div><div class="kb part" data-kit="' + n + '-1"></div>' +
        '<div class="kb part" data-kit="' + n + '-2"></div></div>';
    });
    return h + '</div>';
  }
  function placeKits(t) {
    if (!ART || !ART.shirt || !t.kits) return;
    var parts = [kitParts(t.kits[0]), kitParts(t.kits[1])];
    app.querySelectorAll('[data-kit]').forEach(function (box) {
      var a = box.getAttribute('data-kit').split('-'), c = parts[+a[0]][+a[1]];
      c.style.width = 'calc(var(--u) * ' + c.width + ')';
      c.style.height = 'calc(var(--u) * ' + c.height + ')';
      box.appendChild(c);
    });
  }

  var STAR_COL = ['#7a0010', '#c81010', '#f04800', '#ff9000', '#ffe000'];
  function starPath(cx, cy, r) {
    var p = [];
    for (var i = 0; i < 10; i++) {
      var a = Math.PI / 2 + i * Math.PI / 5, rr = i % 2 ? r * 0.45 : r;
      p.push((cx + rr * Math.cos(a)).toFixed(2) + ',' + (cy - rr * Math.sin(a)).toFixed(2));
    }
    return p.join(' ');
  }
  // A player's stars as the game draws them: the sprite 0x71 + frame (InitPlayerValueDisplayStruct, teams.c)
  var starUrls = {};
  function starsImg(frame) {
    if (!ART || !ART.stars || !ART.stars[frame]) return starsSvg(frame);
    if (!starUrls[frame]) starUrls[frame] = spriteCanvas(ART.stars[frame], function (v) { return ART.pal[v]; }, 1).toDataURL();
    var spr = ART.stars[frame];
    return '<img class="starspr" src="' + starUrls[frame] + '" alt="' + (frame + 1) / 2 + ' stars" ' +
      'style="width:calc(var(--u)*' + spr.w + ');height:calc(var(--u)*' + spr.h + ')">';
  }
  function starsSvg(frame) {
    var halves = frame + 1, full = halves >> 1, half = halves & 1, s = '';
    for (var i = 0; i < full; i++) s += '<polygon points="' + starPath(5 + i * 9, 5, 5) + '" fill="' + STAR_COL[i] + '" stroke="#000" stroke-width=".6"/>';
    if (half) s += '<polygon points="' + starPath(5 + full * 9, 6, 3.2) + '" fill="' + STAR_COL[Math.min(full, 4)] + '" stroke="#000" stroke-width=".5"/>';
    return '<svg viewBox="0 0 46 10" preserveAspectRatio="xMinYMid meet">' + s + '</svg>';
  }

  function esc(s) {
    return String(s).replace(/[&<>"']/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]; });
  }
  function nat(code) { return IX.codes[code] || '???'; }

  // ---- data loading -------------------------------------------------------------------------
  var files = {}, waiting = {};
  WB.loaded = function (file, recs) {
    files[file] = recs;
    (waiting[file] || []).forEach(function (f) { f(recs); });
    delete waiting[file];
  };
  function need(file, cb) {
    if (files[file]) return cb(files[file]);
    if (waiting[file]) return waiting[file].push(cb);
    waiting[file] = [cb];
    var s = document.createElement('script');
    s.src = 'data/f' + file + '.js';
    document.head.appendChild(s);
  }
  function needPlayers(cb) {
    if (WB.players) return cb();
    var s = document.createElement('script');
    s.src = 'data/players.js';
    s.onload = cb;
    document.head.appendChild(s);
  }

  // Where every team sits: its country, its division, the page to go back to.
  var where = {};
  IX.continents.forEach(function (c, ci) {
    c.countries.forEach(function (f) {
      var cn = IX.countries[f];
      cn.groups.forEach(function (g, gi) {
        g.ids.forEach(function (id) {
          where[id] = { country: cn.name, group: g.name, back: cn.groups.length > 1 ? 'div/' + f + '/' + gi : 'country/' + f,
                        ids: g.ids, names: g.names };
        });
      });
    });
  });
  IX.nations.forEach(function (n, ni) {
    n.ids.forEach(function (id) { where[id] = { country: 'NATIONAL TEAMS', group: n.name, back: 'nations/' + ni, ids: n.ids, names: n.names, nat: true }; });
  });

  // ---- pages --------------------------------------------------------------------------------
  // Skills in GazChap's colours (swos.gazchap.com: skill_class0-7), a goalkeeper's left blank as there;
  // the total in the same eight, a step every 5 points (his pages: 12-14 orange, 15-17 amber).
  function skCells(sk, gk) {
    return sk.map(function (v) {
      return gk ? '<td class="sk"></td>' : '<td class="sk v' + v + '">' + v + '</td>';
    }).join('');
  }
  function totCell(t) {
    return t < 0 ? '<td class="tot">-</td>' : '<td class="tot v' + Math.min(7, Math.floor(t / 5)) + '">' + t + '</td>';
  }
  function go(h) { location.hash = '#' + h; }
  function btn(label, href, cls) {
    return '<button class="btn ' + (cls || '') + '" data-go="' + esc(href) + '">' + esc(label) + '</button>';
  }
  function abort(href) { return btn('ABORT', href, 'abort'); }
  function title(t) { return '<div class="title">' + esc(t) + '</div>'; }
  function list(names, hrefs, cols) {
    var c = cols || (names.length > 32 ? 3 : names.length > 12 ? 2 : 1);
    if (c === 1) return '<div class="col">' + names.map(function (n, i) { return btn(n, hrefs[i]); }).join('') + '</div>';
    // The game fills its lists down each column, then the next: the buttons stay in list order and
    // the grid flows by column, --rows tall (--rows2 when a narrower screen allows only two columns;
    // one column reads straight down).
    var n = names.length;
    return '<div class="grid" style="--cols:' + c + ';--rows:' + Math.ceil(n / c) + ';--rows2:' + Math.ceil(n / Math.min(c, 2)) + '">' +
      names.map(function (nm, i) { return btn(nm, hrefs[i]); }).join('') + '</div>';
  }

  // A list of countries or national teams, A to Z (the data's order is the game's, not alphabetical)
  function abcList(names, hrefs) {
    var order = names.map(function (n, i) { return i; });
    order.sort(function (a, b) { return names[a].localeCompare(names[b]); });
    return list(order.map(function (i) { return names[i]; }), order.map(function (i) { return hrefs[i]; }));
  }

  function home() {
    app.innerHTML = '<img class="logo" src="img/logo.png" alt="SWOS United">' +
      title('WORLD 2026-27 DATABASE') +
      btn('CLUB TEAMS', 'clubs', 'wide big') + btn('NATIONAL TEAMS', 'nations', 'wide big') +
      btn('SEARCH PLAYERS', 'search', 'wide big green') +
      (WB.xlsx ? '<a class="btn wide big blue" href="' + esc(WB.xlsx) + '" download data-go="dl:' + esc(WB.xlsx) +
                 '">DOWNLOAD EXCEL</a>' : '') +
      '<a class="btn wide big orange" href="https://swosunited.com/download" target="_blank" rel="noopener" ' +
      'data-go="dl:game">GAME DOWNLOAD</a>' +
      '<div class="version">DATA VERSION ' + esc(IX.version) + '</div>';
  }
  function continents(kind) {
    var conts = kind === 'clubs' ? IX.continents : IX.nations;
    app.innerHTML = '<img class="logo" src="img/logo.png" alt="SWOS United">' +
      title((kind === 'clubs' ? 'CLUB TEAMS' : 'NATIONAL TEAMS') + ' - WORLD') +
      conts.map(function (c, i) { return btn(c.name, kind + '/' + i); }).join('') + abort('');
  }
  function countries(ci) {
    var c = IX.continents[ci];
    if (!c) return go('clubs');
    var names = c.countries.map(function (f) { return IX.countries[f].name; });
    app.innerHTML = title('CLUB TEAMS - ' + c.name) +
      abcList(names, c.countries.map(function (f) { return 'country/' + f; })) + abort('clubs');
  }
  function contOf(file) {
    for (var i = 0; i < IX.continents.length; i++) if (IX.continents[i].countries.indexOf(+file) >= 0) return i;
    return 0;
  }
  function country(f) {
    var cn = IX.countries[f];
    if (!cn) return go('clubs');
    if (cn.groups.length === 1) {
      var g = cn.groups[0];
      app.innerHTML = title(cn.name) + list(g.names, g.ids.map(function (id) { return 'team/' + id; })) + abort('clubs/' + contOf(f));
      return;
    }
    app.innerHTML = title(cn.name) + list(cn.groups.map(function (g) { return g.name; }),
      cn.groups.map(function (g, gi) { return 'div/' + f + '/' + gi; }), cn.groups.length > 14 ? 2 : 1) + abort('clubs/' + contOf(f));
  }
  function division(f, gi) {
    var cn = IX.countries[f], g = cn && cn.groups[gi];
    if (!g) return go('clubs');
    app.innerHTML = title(cn.name + ' - ' + g.name) + list(g.names, g.ids.map(function (id) { return 'team/' + id; })) + abort('country/' + f);
  }
  function nations(ni) {
    var n = IX.nations[ni];
    if (!n) return go('nations');
    app.innerHTML = title('NATIONAL TEAMS - ' + n.name) + abcList(n.names, n.ids.map(function (id) { return 'team/' + id; })) + abort('nations');
  }

  // ---- the team -----------------------------------------------------------------------------
  var teamSort = { key: null, dir: 1 };
  function team(id) {
    var file = id.split('-')[0];
    app.innerHTML = '<div class="loading shadow">LOADING...</div>';
    need(file, function (recs) {
      var t = recs[id];
      if (!t) return go('');
      drawTeam(id, t);
    });
  }
  function drawTeam(id, t) {
    var w = where[id] || { country: '', group: '', back: '' };
    var rank = IX.rank[id];
    var rows = t.p.map(function (p, i) {
      var sk = p.slice(5, 12);
      var tot = p[3] ? sk.reduce(function (a, b) { return a + b; }, 0) : 0;
      return { i: i, p: p, sk: sk, tot: tot, top: topSkills(p[0], p[3], sk, p[12]), val: valueK(p[12]), star: starFrame(p[12]) };
    });
    var sorted = rows.slice();
    if (teamSort.key !== null) {
      var k = teamSort.key, d = teamSort.dir;
      sorted.sort(function (a, b) {
        var x = sortVal(a, k), y = sortVal(b, k);
        return (x < y ? -1 : x > y ? 1 : a.i - b.i) * d;
      });
    }
    var head = ['', '#', 'NAME', 'POS', 'NAT'].concat(SKILLS, ['TOT', 'SKILLS', 'VALUE', 'RATING']);
    var keys = [null, 'nr', 'name', 'pos', 'nat', 0, 1, 2, 3, 4, 5, 6, 'tot', 'top', 'val', 'val'];
    var h = '<table class="squad"><thead><tr>' + head.map(function (x, i) {
      var cls = i === 2 ? ' class="l"' : i === 0 ? ' class="face"' : '';
      return '<th' + cls + (keys[i] !== null ? ' data-sort="' + keys[i] + '" style="cursor:pointer"' : '') +
        (typeof keys[i] === 'number' ? ' title="' + SKILL_NAMES[keys[i]] + '"' : '') + '>' + x + '</th>';
    }).join('') + '</tr></thead><tbody>';
    sorted.forEach(function (r, n) {
      var p = r.p, slot = r.i < 11 ? 's1' : r.i < 16 ? 's2' : 's3';
      if (teamSort.key === null && (r.i === 11 || r.i === 16)) h += '<tr class="gap"><td colspan="16"></td></tr>';
      h += '<tr class="' + slot + (p[3] === 0 ? ' gk' : '') + '">' +
        '<td class="face">' + faceImg(p[4]) + '</td>' +
        '<td class="nr">' + p[2] + '</td>' +
        '<td class="name">' + esc(p[0]) + '</td>' +
        '<td>' + POS[p[3]] + '</td>' +
        '<td>' + nat(p[1]) + '</td>' +
        skCells(r.sk, p[3] === 0) + totCell(p[3] ? r.tot : -1) +
        '<td class="top">' + r.top + '</td>' +
        '<td class="val">' + fmtK(r.val) + '</td>' +
        '<td class="stars">' + starsImg(r.star) + '</td></tr>';
    });
    // totals: skills over the outfield players (a keeper's are 0), the value over everyone
    var out = rows.filter(function (r) { return r.p[3] !== 0; }), n = out.length || 1;
    var sums = [0, 1, 2, 3, 4, 5, 6].map(function (k) { return out.reduce(function (a, r) { return a + r.sk[k]; }, 0); });
    var tsum = out.reduce(function (a, r) { return a + r.tot; }, 0);
    var vsum = rows.reduce(function (a, r) { return a + r.val; }, 0);
    var avgStar = Math.round(rows.reduce(function (a, r) { return a + r.star; }, 0) / (rows.length || 1));
    h += '</tbody><tfoot><tr class="first"><td colspan="5" class="lbl">TOTAL</td>' +
      sums.map(function (s) { return '<td>' + s + '</td>'; }).join('') + '<td>' + tsum + '</td><td></td><td class="val">' + fmtK(vsum) + '</td><td></td></tr>' +
      '<tr><td colspan="5" class="lbl">AVERAGE</td>' + sums.map(function (s) { return '<td>' + (s / n).toFixed(1) + '</td>'; }).join('') +
      '<td>' + (tsum / n).toFixed(1) + '</td><td></td><td class="val">' + fmtK(vsum / (rows.length || 1)) + '</td><td class="stars">' + starsImg(avgStar) + '</td></tr></tfoot></table>';

    var tc = t.tc >= 0 && t.tc < 12 ? t.tc : 0;
    var side = '<div class="side">' + pitch(t, tc) + '<div class="tactics">' +
      TACTICS.map(function (x, i) { return '<div class="' + (i === tc ? 'on' : '') + '">' + x + '</div>'; }).join('') + '</div>' +
      '<div class="teamside">' + kitsHtml(t) + '<div class="info">' +
      (t.co ? '<b>COACH</b><span>' + esc(t.co) + '</span>' : '') +
      '<b>SQUAD</b><span>' + rows.length + ' PLAYERS</span>' +
      '<b>VALUE</b><span>' + fmtK(vsum) + '</span>' +
      (rank ? '<b>RANKING</b><span>' + rank[0] + ' (' + esc(rank[1]) + ')</span>' : '') +
      '</div></div></div>';

    var nav = prevNext(id, w);
    app.innerHTML = '<div class="title team">' + esc(t.n) + '</div>' +
      '<div class="sub shadow">(' + esc(w.nat ? 'NATIONAL TEAM - ' + w.group : w.country + (w.group && w.group !== w.country && w.group !== 'GUEST CLUBS' ? ' - ' + w.group : '')) + ')</div>' +
      '<div class="team"><div class="tablewrap">' + h + '</div>' + side + '</div>' +
      '<div class="navrow">' + nav + '</div>';
    placeKits(t);
    select();
    app.querySelectorAll('th[data-sort]').forEach(function (th) {
      th.onclick = function () {
        var k = th.getAttribute('data-sort');
        k = /^\d$/.test(k) ? +k : k;
        if (k === 'nr' && teamSort.key === null) return;
        if (teamSort.key === k) { if (teamSort.dir === -1) teamSort.dir = 1; else { teamSort.key = null; } }
        else { teamSort.key = k; teamSort.dir = typeof k === 'number' || k === 'tot' || k === 'val' ? -1 : 1; }
        if (k === 'nr') { teamSort.key = null; }
        drawTeam(id, t);
      };
    });
  }
  function sortVal(r, k) {
    if (typeof k === 'number') return r.sk[k];
    switch (k) {
      case 'nr': return r.p[2];
      case 'name': return r.p[0];
      case 'pos': return r.p[3];
      case 'nat': return nat(r.p[1]);
      case 'tot': return r.tot;
      case 'top': return r.top;
      case 'val': return r.p[12];
    }
    return 0;
  }
  function prevNext(id, w) {
    var i = w.ids ? w.ids.indexOf(id) : -1, s = '';
    s += i > 0 ? btn('< ' + w.names[i - 1], 'team/' + w.ids[i - 1]) : '';
    s += btn('EXIT', w.back || '', 'abort exit');
    s += w.ids && i + 1 < w.ids.length ? btn(w.names[i + 1] + ' >', 'team/' + w.ids[i + 1]) : '';
    return s;
  }
  function pitch(t, tc) {
    var pos = SIDE_PITCH[tc], s = '';
    for (var i = 0; i < 11 && i < t.p.length; i++) {
      var x = pos[i * 3], y = pos[i * 3 + 1], fl = pos[i * 3 + 2];
      var nm = extractSurname(t.p[i][0], x === 0x42 ? 15 : 10, -1);
      var tr = fl & 0x8000 ? 'none' : fl & 0x4000 ? 'translateX(-100%)' : 'translateX(-50%)';
      s += '<div class="nm" style="left:calc(var(--u)*' + (x + 3) + ');top:calc(var(--u)*' + (y + 2) + ');transform:' + tr + '">' + esc(nm) + '</div>';
    }
    var lines = '<svg class="lines" viewBox="0 0 140 131" fill="none" stroke="#fff" stroke-opacity=".8" stroke-width=".9">' +
      '<rect x="3" y="3" width="134" height="125"/><line x1="3" y1="65.5" x2="137" y2="65.5"/><circle cx="70" cy="65.5" r="13"/>' +
      '<rect x="40" y="3" width="60" height="20"/><rect x="55" y="3" width="30" height="8"/><path d="M60 23 A12 12 0 0 0 80 23"/>' +
      '<rect x="40" y="108" width="60" height="20"/><rect x="55" y="120" width="30" height="8"/><path d="M60 108 A12 12 0 0 1 80 108"/></svg>';
    return '<div class="pitch">' + lines + s + '</div>';
  }

  // ---- the search ---------------------------------------------------------------------------
  var MODES = ['ANY', 'AT LEAST', 'UP TO', 'EXACTLY'];
  var SORTS = [['name', 'NAME'], ['team', 'TEAM'], ['league', 'LEAGUE'], ['pos', 'POSITION'], ['nat', 'NATIONALITY'],
    ['val', 'VALUE'], ['tot', 'TOTAL SKILLS']].concat(SKILL_NAMES.map(function (n, i) { return ['s' + i, n]; }));
  function params() {
    var q = {}, h = location.hash.split('?')[1] || '';
    h.split('&').forEach(function (kv) { if (kv) { var a = kv.split('='); q[decodeURIComponent(a[0])] = decodeURIComponent(a[1] || ''); } });
    return q;
  }
  function sel(name, opts, cur) {
    return '<select name="' + name + '">' + opts.map(function (o) {
      var v = Array.isArray(o) ? o[0] : o, l = Array.isArray(o) ? o[1] : o;
      return '<option value="' + esc(v) + '"' + (String(v) === String(cur) ? ' selected' : '') + '>' + esc(l) + '</option>';
    }).join('') + '</select>';
  }
  function search() {
    app.innerHTML = '<div class="loading shadow">LOADING PLAYERS...</div>';
    needPlayers(drawSearch);
  }
  function drawSearch() {
    var P = WB.players, q = params();
    var natsUsed = {};
    P.rows.forEach(function (r) { natsUsed[r[3]] = 1; });
    var natOpts = [['', 'ANY']].concat(Object.keys(natsUsed).map(Number).sort(function (a, b) { return nat(a) < nat(b) ? -1 : 1; })
      .map(function (c) { return [c, nat(c)]; }));
    var valOpts = [['', '-']];
    for (var d = 1; d <= 76; d++) if (VALUE_BASES[d] && (!valOpts.length || valOpts[valOpts.length - 1][0] !== VALUE_BASES[d])) valOpts.push([VALUE_BASES[d], fmtK(VALUE_BASES[d])]);
    var f = '<form class="sform" id="sform">' +
      '<div class="frow"><label>PLAYER</label><input name="name" value="' + esc(q.name || '') + '" placeholder="NAME (!NAME EXCLUDES)">' +
      '<label>TEAM</label><input name="team" value="' + esc(q.team || '') + '" placeholder="TEAM (!TEAM EXCLUDES)">' +
      '<label>LEAGUE</label><input name="league" value="' + esc(q.league || '') + '" placeholder="COUNTRY OR LEAGUE"></div>' +
      '<div class="frow"><label>POSITION</label>' + sel('pos', [['', 'ANY']].concat(POS.map(function (p, i) { return [i, p]; })), q.pos) +
      '<label>NATIONALITY</label>' + sel('nat', natOpts, q.nat) +
      '<label>TEAMS</label>' + sel('kind', [['', 'ALL'], ['c', 'CLUBS'], ['n', 'NATIONAL']], q.kind) +
      '<label>VALUE</label>' + sel('vm', MODES.map(function (m, i) { return [i, m]; }), q.vm || 0) + sel('v', valOpts, q.v) + '</div>' +
      '<div class="frow skills">' + SKILL_NAMES.map(function (n, i) {
        return '<span class="sk1"><label>' + n + '</label>' + sel('m' + i, MODES.map(function (m, k) { return [k, m]; }), q['m' + i] || 0) +
          sel('s' + i, [0, 1, 2, 3, 4, 5, 6, 7], q['s' + i] || 0) + '</span>';
      }).join('') + '</div>' +
      '<div class="frow"><label>SORT BY</label>' + sel('sort', SORTS, q.sort || 'val') +
      sel('dir', [['d', 'HIGH TO LOW'], ['a', 'LOW TO HIGH']], q.dir || 'd') +
      '<label>PER PAGE</label>' + sel('per', [50, 100, 250, 500], q.per || 100) +
      '<button class="btn green" type="submit">SEARCH</button><button class="btn" type="button" id="sreset">RESET</button></div></form>';
    var res = Object.keys(q).length ? results(q) : '';
    app.innerHTML = title('SEARCH PLAYERS') + f + res + abort('');
    document.getElementById('sform').onsubmit = function (e) {
      e.preventDefault();
      var fd = new FormData(e.target), parts = [];
      fd.forEach(function (v, k) { if (v !== '' && !(/^m\d$|^vm$/.test(k) && v === '0') && !(/^s\d$/.test(k) && fd.get('m' + k[1]) === '0')) parts.push(encodeURIComponent(k) + '=' + encodeURIComponent(v)); });
      parts.push('p=0');
      go('search?' + parts.join('&'));
    };
    document.getElementById('sreset').onclick = function () { go('search'); };
    select();
  }
  function textTest(pattern) {
    if (!pattern) return null;
    var neg = pattern[0] === '!', s = (neg ? pattern.slice(1) : pattern).trim().toUpperCase();
    if (!s) return null;
    return function (x) { return (x.indexOf(s) >= 0) !== neg; };
  }
  function cmp(mode, a, b) { return mode == 1 ? a >= b : mode == 2 ? a <= b : mode == 3 ? a === b : true; }
  function results(q) {
    var P = WB.players;
    var tName = textTest(q.name), tTeam = textTest(q.team), tLg = textTest(q.league);
    var pos = q.pos === undefined || q.pos === '' ? -1 : +q.pos, natq = q.nat === undefined || q.nat === '' ? -1 : +q.nat;
    var vm = +(q.vm || 0), v = +(q.v || 0);
    var sm = [], sv = [];
    for (var i = 0; i < 7; i++) { sm.push(+(q['m' + i] || 0)); sv.push(+(q['s' + i] || 0)); }
    var hits = [];
    P.rows.forEach(function (r) {
      var tm = P.teams[r[1]], lg = P.leagues[tm[2]];
      if (q.kind === 'c' && /^NATIONAL TEAMS/.test(lg)) return;
      if (q.kind === 'n' && !/^NATIONAL TEAMS/.test(lg)) return;
      if (pos >= 0 && r[2] !== pos) return;
      if (natq >= 0 && r[3] !== natq) return;
      if (tName && !tName(r[0])) return;
      if (tTeam && !tTeam(tm[1])) return;
      if (tLg && !tLg(lg)) return;
      if (vm && !cmp(vm, valueK(r[11]), v)) return;
      for (var k = 0; k < 7; k++) if (sm[k] && !cmp(sm[k], r[4 + k], sv[k])) return;
      hits.push(r);
    });
    var key = q.sort || 'val', dir = (q.dir || 'd') === 'd' ? -1 : 1;
    function kv(r) {
      if (key[0] === 's' && key.length === 2) return r[4 + +key[1]];
      switch (key) {
        case 'name': return r[0];
        case 'team': return P.teams[r[1]][1];
        case 'league': return P.leagues[P.teams[r[1]][2]];
        case 'pos': return r[2];
        case 'nat': return nat(r[3]);
        case 'tot': return r[2] ? r[4] + r[5] + r[6] + r[7] + r[8] + r[9] + r[10] : -1;
      }
      return r[11];
    }
    hits.sort(function (a, b) { var x = kv(a), y = kv(b); return (x < y ? -1 : x > y ? 1 : (a[0] < b[0] ? -1 : 1)) * dir; });
    var per = +(q.per || 100), page = +(q.p || 0), pages = Math.max(1, Math.ceil(hits.length / per));
    page = Math.min(page, pages - 1);
    var h = '<div class="sub shadow">' + hits.length + ' PLAYERS FOUND' + (pages > 1 ? ' - PAGE ' + (page + 1) + ' OF ' + pages : '') + '</div>';
    h += '<table class="squad results"><thead><tr><th class="l">NAME</th><th class="l">TEAM</th><th class="l">LEAGUE</th><th>POS</th><th>NAT</th>' +
      SKILLS.map(function (s, i) { return '<th title="' + SKILL_NAMES[i] + '">' + s + '</th>'; }).join('') +
      '<th>TOT</th><th>SKILLS</th><th>VALUE</th><th>RATING</th></tr></thead><tbody>';
    hits.slice(page * per, page * per + per).forEach(function (r) {
      var tm = P.teams[r[1]], sk = r.slice(4, 11);
      h += '<tr class="s1 link' + (r[2] === 0 ? ' gk' : '') + '" data-go="team/' + tm[0] + '"><td class="name">' + esc(r[0]) + '</td><td class="tname">' + esc(tm[1]) + '</td>' +
        '<td class="lg">' + esc(P.leagues[tm[2]]) + '</td><td>' + POS[r[2]] + '</td><td>' + nat(r[3]) + '</td>' +
        skCells(sk, r[2] === 0) + totCell(r[2] ? sk.reduce(function (a, b) { return a + b; }, 0) : -1) +
        '<td class="top">' + topSkills(r[0], r[2], sk, r[11]) + '</td><td class="val">' + fmtK(valueK(r[11])) + '</td>' +
        '<td class="stars">' + starsImg(starFrame(r[11])) + '</td></tr>';
    });
    h += '</tbody></table>';
    h = '<div class="tablewrap">' + h + '</div>';
    if (pages > 1) {
      var base = location.hash.slice(1).replace(/&?p=\d+/, '');
      h += '<div class="pager">' + (page > 0 ? btn('< PREVIOUS', base + '&p=' + (page - 1)) : '') +
        (page + 1 < pages ? btn('NEXT >', base + '&p=' + (page + 1)) : '') + '</div>';
    }
    return h;
  }

  // ---- the selected entry: as the game's, one always lit, moved by the mouse or the keys ---------
  var selEl = null, lastSel = {};
  function setSel(el) {
    if (selEl) selEl.classList.remove('sel');
    selEl = el;
    if (el) { el.classList.add('sel'); lastSel[location.hash] = el.getAttribute('data-go'); }
  }
  function select() {
    var want = lastSel[location.hash], btns = app.querySelectorAll('.btn[data-go]'), pick = null;
    for (var i = 0; i < btns.length; i++) if (btns[i].getAttribute('data-go') === want) pick = btns[i];
    setSel(pick || btns[0] || null);
  }
  app.addEventListener('mouseover', function (e) {
    var b = e.target.closest('.btn[data-go]');
    if (b && b !== selEl) setSel(b);
  });
  document.addEventListener('keydown', function (e) {
    if (/INPUT|SELECT|TEXTAREA/.test(document.activeElement.tagName)) return;
    var dir = { ArrowUp: [0, -1], ArrowDown: [0, 1], ArrowLeft: [-1, 0], ArrowRight: [1, 0] }[e.key];
    if (e.key === 'Enter' || e.key === ' ') { if (selEl) { e.preventDefault(); selEl.click(); } return; }
    if (e.key === 'Escape') { var ab = app.querySelector('.btn.abort[data-go]'); if (ab) ab.click(); return; }
    if (!dir || !selEl) return;
    e.preventDefault();
    var r0 = selEl.getBoundingClientRect(), cx = r0.left + r0.width / 2, cy = r0.top + r0.height / 2, best = null, bd = 1e9;
    app.querySelectorAll('.btn[data-go]').forEach(function (b) {
      if (b === selEl) return;
      var r = b.getBoundingClientRect(), x = r.left + r.width / 2, y = r.top + r.height / 2;
      var along = (x - cx) * dir[0] + (y - cy) * dir[1];
      if (along <= 1) return;
      var across = Math.abs((x - cx) * dir[1]) + Math.abs((y - cy) * dir[0]);
      var d = along + across * 3;
      if (d < bd) { bd = d; best = b; }
    });
    if (best) { setSel(best); best.scrollIntoView({ block: 'nearest' }); }
  });

  // ---- routing ------------------------------------------------------------------------------
  function route() {
    var h = location.hash.replace(/^#/, ''), path = h.split('?')[0], a = path.split('/');
    window.scrollTo(0, 0);
    if (a[0] !== 'team') teamSort = { key: null, dir: 1 };
    switch (a[0]) {
      case 'clubs': return a[1] !== undefined ? countries(+a[1]) : continents('clubs');
      case 'nations': return a[1] !== undefined ? nations(+a[1]) : continents('nations');
      case 'country': return country(a[1]);
      case 'div': return division(a[1], +a[2]);
      case 'team': return team(a[1]);
      case 'search': return search();
    }
    home();
  }
  function routeAndSelect() { route(); select(); }
  document.addEventListener('click', function (e) {
    var el = e.target.closest('[data-go]');
    if (el && el.getAttribute('data-go').indexOf('dl:') === 0) return;   // (a download or outside link: the link's own)
    if (el) { e.preventDefault(); go(el.getAttribute('data-go')); }
  });
  window.addEventListener('hashchange', routeAndSelect);

  var bgBtn = document.getElementById('bgswitch');
  function setBg(b) {
    document.body.className = 'bg-' + b;
    bgBtn.textContent = b === 'blue' ? 'PURPLE' : 'BLUE';
    try { localStorage.setItem('wb-bg', b); } catch (e) { /* (file:// in some browsers) */ }
  }
  var saved = null;
  try { saved = localStorage.getItem('wb-bg'); } catch (e) { /* */ }
  setBg(saved === 'purple' ? 'purple' : 'blue');   // (blue unless the viewer picked purple)
  bgBtn.onclick = function () { setBg(document.body.className === 'bg-blue' ? 'purple' : 'blue'); };
  routeAndSelect();
})();
