// Il rapporto della «Prova sul vero» in JavaScript: stessi risultati della copia Python e del firmware
// (polpo/test/golden/prova_rapporto.json e prova_segnalazione.md).
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { leggiRapporto, righe, riassunto, testoSegnalazione, ultimoRapporto, PASSI, RapportoNonValido } from "../../../assets/js/studio/protocolli/prova.js";

const GOLDEN = new URL("../../../../polpo/test/golden/", import.meta.url);
const esempio = () => leggiRapporto(fs.readFileSync(new URL("prova_rapporto.json", GOLDEN)));

test("legge il rapporto del firmware", () => {
  const r = esempio();
  assert.deepEqual(r.passi.map((p) => p.id), Object.keys(PASSI));
  assert.equal(riassunto(r), "8 va · 1 non va · 1 saltati · 1 non fatti");
  assert.deepEqual(righe(r)[3], ["Batteria", "va", "livello (%) = 82, in carica = no", ""]);
});

test("testo per la segnalazione identico a quello di Polpo Studio per PC", () => {
  assert.equal(testoSegnalazione(esempio()), fs.readFileSync(new URL("prova_segnalazione.md", GOLDEN), "utf8"));
});

test("rapporti non validi", () => {
  for (const [dati, motivo] of [
    ["non json", /JSON/],
    ["[]", /non è un rapporto/],
    [JSON.stringify({ tipo: "polpo-prova" }), /Versione/],
    [JSON.stringify({ tipo: "polpo-prova", versione: true, passi: [] }), /Versione/],
    [JSON.stringify({ tipo: "polpo-prova", versione: 9, passi: [] }), /più nuova/],
    [JSON.stringify({ tipo: "polpo-prova", versione: 1, passi: [{ id: 3 }] }), /rovinati/],
  ]) assert.throws(() => leggiRapporto(dati), (e) => e instanceof RapportoNonValido && motivo.test(e.message));
});

test("ultimo rapporto", () => {
  assert.equal(ultimoRapporto(["prova-0007.json", "prova-0012.json", "wifi.csv", "prova-x.json"]), "prova-0012.json");
  assert.equal(ultimoRapporto(["test_sd.txt"]), null);
});
