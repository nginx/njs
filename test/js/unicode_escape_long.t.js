/*---
includes: []
flags: []
---*/

var a = "\u{000FFFF}";
if (a.length !== 1) {
    throw "length: " + a.length;
}

if (a.charCodeAt(0) !== 0xFFFF) {
    throw "charCode: " + a.charCodeAt(0);
}

var b = "\u{0000000000000000041}";
if (b !== "A") {
    throw "b: " + b;
}

var c = "\u{1F600}";
if (c.codePointAt(0) !== 0x1F600) {
    throw "codePointAt: " + c.codePointAt(0);
}
