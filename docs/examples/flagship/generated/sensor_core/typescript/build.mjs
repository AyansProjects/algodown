// Source: sensor_core.md
// Node runs the source tests directly. Ship JavaScript for imports from node_modules.
import { readFileSync, writeFileSync } from "node:fs";
import { stripTypeScriptTypes } from "node:module";
for (const name of ["mdc", "sensor_core"]) {
  const source = readFileSync(name + ".ts", "utf8").replace('from "./mdc.ts"', 'from "./mdc.js"');
  writeFileSync(name + ".js", stripTypeScriptTypes(source));
}
