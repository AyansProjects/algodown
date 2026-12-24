// Source: sensor_core.md
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";

const { Score } = process.env.TEST_TS ? await import("./sensor_core.ts") : await import("./sensor_core.js");
const coefficients = [-0.35, 1.02, 0.0004];

test("all shared vectors", () => {
  const csv = readFileSync(new URL("./test_vectors.csv", import.meta.url), "utf8");
  const rows = csv.trimEnd().split(/\r?\n/).slice(1).map(row => row.split(","));
  assert.equal(rows.length, 1000);
  const { v0, v1, v2 } = Score(rows.map(row => Number(row[0])), coefficients);
  for (const column of [v0, v1, v2]) assert.equal(column.length, rows.length);
  for (const [i, [, value, score, alert]] of rows.entries()) {
    assert.ok(Math.abs(v0[i] - Number(value)) <= 1e-9, "calibration " + i);
    assert.ok(Math.abs(v1[i] - Number(score)) <= 1e-9, "EWMA " + i);
    assert.equal(v2[i], JSON.parse(alert), "alert " + i);
  }
  console.log("E4 vectors", rows.length);
});

test("validation", () => {
  function rejects(raw, coeffs, message) {
    assert.throws(() => Score(raw, coeffs), { name: "MdcError", message });
  }
  rejects([], coefficients, "EmptyInput");
  console.log("E4 passed EmptyInput");
  for (const bad of [NaN, Infinity, -Infinity]) {
    rejects([25, bad], coefficients, "NonFiniteInput");
    rejects([25], [1, bad, 0], "NonFiniteInput");
  }
  console.log("E4 passed NonFiniteInput");
  for (const n of [0, 2, 4]) rejects([25], Array(n).fill(1), "InvalidCoefficients");
  console.log("E4 passed InvalidCoefficients");
});

test("strict threshold, tenth sample and reset", () => {
  const raw = [40, ...Array(11).fill(41), ...Array(100).fill(25)];
  const { v1, v2 } = Score(raw, [0, 1, 0]);
  assert.equal(v1[0], 0.75);
  assert.deepEqual(v2.slice(0, 12), [...Array(10).fill(false), true, true]);
  assert.equal(v2.at(-1), false);
  console.log("E4 passed boundary");
});
