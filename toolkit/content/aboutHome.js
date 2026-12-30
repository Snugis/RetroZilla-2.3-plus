/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

// about:home JS

// XPCOM preferences integration
var prefs = Components.classes["@mozilla.org/preferences-service;1"].getService(Components.interfaces.nsIPrefBranch);

var aboutHomeAutofocus = prefs.getBoolPref("rzHome.autofocus");
var searchEngineURL;
var currentUsedVersion = prefs.getIntPref("retrozilla.version");

//check to see if custom search pref url exists
var prefServiceBranch = Components.classes["@mozilla.org/preferences-service;1"]
	.getService(Components.interfaces.nsIPrefService).getBranch("");
if(prefServiceBranch.getPrefType('rzHome.customsearch')){
	//key exist!
	searchEngineURL = prefs.getCharPref("rzHome.customsearch");
} else {
	// use DuckDuckGo Lite for now because Google does not want to play nice
	searchEngineURL = "https://duckduckgo.com/lite/?q=";
	//var searchEngineURL = "http://www.google.com/search?q=";
}

// autofocus function
function autoFocus() {
	document.getElementById("rzSearch").focus();
}

// update checker function
// The version file is only read as text and never executed: this page has
// chrome privileges, so a remote <script> would get full access to the PC.
var VERSION_URL = "https://raw.githubusercontent.com/rn10950/RetroZilla/master/update/currentReleaseVersion.js";

function checkForUpdate() {
	if (prefs.getPrefType("rzHome.updatecheck") && !prefs.getBoolPref("rzHome.updatecheck")) {
		return;
	}
	var req = new XMLHttpRequest();
	req.open("GET", VERSION_URL, true);
	req.overrideMimeType("text/plain");
	req.onload = function() {
		if (req.status != 200) {
			return;
		}
		var match = /return\s+(\d+)\s*;/.exec(req.responseText);
		if (match && currentUsedVersion < parseInt(match[1], 10)) {
			document.getElementById("updateNotifier").setAttribute("class", "showUpdate");
		}
	};
	req.send(null);
}

// "Old PC mode": settings that save CPU time on Pentium II/III class machines
var OLD_PC_PREFS = [
	// [name, type, value]
	["image.animation_mode", "Char", "once"],	// animated GIFs play only once
	["network.prefetch-next", "Bool", false],	// no background downloads
	["content.notify.interval", "Int", 750000],	// redraw less often while loading
	["content.notify.backoffcount", "Int", 5],
	["content.max.tokenizing.time", "Int", 360000]	// stay responsive while loading
];

function setOldPCMode(enabled) {
	for (var i = 0; i < OLD_PC_PREFS.length; i++) {
		var name = OLD_PC_PREFS[i][0];
		var type = OLD_PC_PREFS[i][1];
		var value = OLD_PC_PREFS[i][2];
		if (enabled) {
			// never overwrite something the user has set
			if (!prefs.prefHasUserValue(name)) {
				prefs["set" + type + "Pref"](name, value);
			}
		} else if (prefs.prefHasUserValue(name) && prefs["get" + type + "Pref"](name) == value) {
			prefs.clearUserPref(name);
		}
	}
	prefs.setBoolPref("rzHome.oldpcmode", enabled);
}

// Speed switches: [checkbox id, pref, type, value while the box is ticked]
var SPEED_SWITCHES = [
	["rzNoImages", "permissions.default.image", "Int", 2],
	["rzNoScript", "javascript.enabled", "Bool", false],
	["rzLitePages", "general.useragent.override", "Char",
		"Opera/9.80 (J2ME/MIDP; Opera Mini/8.0; U; en) Presto/2.12 Version/12.16"]
];

function isSwitchOn(s) {
	return prefs.getPrefType(s[1]) != 0 && prefs["get" + s[2] + "Pref"](s[1]) == s[3];
}

function setSwitch(id, on) {
	for (var i = 0; i < SPEED_SWITCHES.length; i++) {
		var s = SPEED_SWITCHES[i];
		if (s[0] != id) {
			continue;
		}
		if (on) {
			prefs["set" + s[2] + "Pref"](s[1], s[3]);
		} else if (prefs.prefHasUserValue(s[1])) {
			prefs.clearUserPref(s[1]);
		}
	}
}

// onload function (used to allow for autofocus)
window.onload = function() {
	if (aboutHomeAutofocus == true) {
		autoFocus();
	}
	// set current year
	var d = new Date();
	var cYear = d.getFullYear();
	document.getElementById("currentYear").innerHTML = cYear;
	document.getElementById("rzOldPC").checked =
		prefs.getPrefType("rzHome.oldpcmode") != 0 && prefs.getBoolPref("rzHome.oldpcmode");
	for (var i = 0; i < SPEED_SWITCHES.length; i++) {
		document.getElementById(SPEED_SWITCHES[i][0]).checked = isSwitchOn(SPEED_SWITCHES[i]);
	}
	// wait until the page is shown before using the network
	setTimeout(checkForUpdate, 1500);
};

// function that runs when the "Search" button is clicked
function rzSearch() {
	var searchQuery = document.getElementById("rzSearch").value;
	var searchURL = searchEngineURL + encodeURIComponent(searchQuery);
	window.location.replace(searchURL);
}
