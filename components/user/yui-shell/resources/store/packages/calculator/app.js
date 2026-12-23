var CALC_KEYS = ["C", "±", "%", "÷", "7", "8", "9", "×", "4", "5", "6", "-", "1", "2", "3", "+", "0", ".", "="];

var CalcState = {
  current: "0",
  previous: null,
  op: null,
  fresh: true,
  expr: "",
  history: []
};

function calcLoad() {
  YUI.log("[calculator] onLoad");
  calcRender();
}

function calcRender() {
  YUI.update([
    { target: "calc_display", change: { text: CalcState.current } },
    { target: "calc_expr", change: { text: CalcState.expr } },
    { target: "calc_history", change: { text: CalcState.history.length ? CalcState.history.join("\n") : "No calculations yet.\nTry 7 + 8 =" } }
  ]);
}

function calcNum(v) {
  var n = parseFloat(v);
  if (isNaN(n)) return 0;
  if (Math.abs(n) < 0.0000001) return 0;
  var s = "" + Math.round(n * 1000000) / 1000000;
  return s;
}

function calcApply(a, b, op) {
  if (op === "+") return a + b;
  if (op === "-" || op === "-") return a - b;
  if (op === "×" || op === "*") return a * b;
  if (op === "÷" || op === "/") {
    if (b === 0) return null;
    return a / b;
  }
  return b;
}

function calcPress(key) {
  if (key === "C") {
    CalcState.current = "0";
    CalcState.previous = null;
    CalcState.op = null;
    CalcState.expr = "";
    CalcState.fresh = true;
    return;
  }
  if (key === "±") {
    if (CalcState.current !== "0" && CalcState.current !== "Error") {
      CalcState.current = CalcState.current.charAt(0) === "-" ?
        CalcState.current.substring(1) : "-" + CalcState.current;
    }
    return;
  }
  if (key === "%") {
    if (CalcState.current !== "Error") {
      CalcState.current = calcNum(parseFloat(CalcState.current) / 100);
      CalcState.fresh = true;
    }
    return;
  }
  if (key === "÷" || key === "×" || key === "-" || key === "-" || key === "+") {
    if (CalcState.current === "Error") return;
    var cur = parseFloat(CalcState.current);
    if (CalcState.previous !== null && CalcState.op !== null && !CalcState.fresh) {
      var res = calcApply(CalcState.previous, cur, CalcState.op);
      if (res === null) {
        CalcState.current = "Error";
        CalcState.previous = null;
        CalcState.op = null;
        CalcState.expr = "Division by zero";
        return;
      }
      CalcState.previous = parseFloat(calcNum(res));
      CalcState.current = calcNum(res);
    } else {
      CalcState.previous = cur;
    }
    CalcState.op = key;
    CalcState.fresh = true;
    CalcState.expr = calcNum(CalcState.previous) + " " + key;
    return;
  }
  if (key === "=") {
    if (CalcState.current === "Error") return;
    if (CalcState.previous !== null && CalcState.op !== null) {
      var a = CalcState.previous;
      var b = parseFloat(CalcState.current);
      var r = calcApply(a, b, CalcState.op);
      var line = calcNum(a) + " " + CalcState.op + " " + calcNum(b) + " = ";
      if (r === null) {
        CalcState.current = "Error";
        CalcState.expr = "Division by zero";
        CalcState.history.push(line + "Error");
      } else {
        CalcState.current = calcNum(r);
        CalcState.expr = line + CalcState.current;
        CalcState.history.push(CalcState.expr);
        if (CalcState.history.length > 6) CalcState.history.shift();
      }
      CalcState.previous = null;
      CalcState.op = null;
      CalcState.fresh = true;
      YUI.log("[calculator] " + CalcState.current);
    }
    return;
  }
  if (key === ".") {
    if (CalcState.fresh || CalcState.current === "Error") {
      CalcState.current = "0.";
      CalcState.fresh = false;
    } else if (CalcState.current.indexOf(".") < 0) {
      CalcState.current += ".";
    }
    return;
  }
  if (key >= "0" && key <= "9") {
    if (CalcState.fresh || CalcState.current === "Error") {
      CalcState.current = key;
      CalcState.fresh = false;
    } else if (CalcState.current === "0") {
      CalcState.current = key;
    } else if (CalcState.current.length < 14) {
      CalcState.current += key;
    }
    return;
  }
}

function calcClick(layerId) {
  if (!layerId || layerId.indexOf("calc_key_") !== 0) return;
  var idx = parseInt(layerId.substring(9), 10);
  if (isNaN(idx) || idx < 0 || idx >= CALC_KEYS.length) return;
  calcPress(CALC_KEYS[idx]);
  calcRender();
}
