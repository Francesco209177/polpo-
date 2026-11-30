// Il rapporto della «Prova sul vero» del Polpo: lettura, tabella e testo per una segnalazione su GitHub.
// Copia JavaScript di studio/polpo_studio/protocols/prova.py: stesso testo per i casi di polpo/test/golden/prova_*.

/** I passi nello stesso ordine del firmware (polpo_core/src/polpo/prova/rapporto.cpp). */
export const PASSI = Object.freeze({
  schermo: "Schermo",
  tastiera: "Tastiera",
  suono: "Suono",
  batteria: "Batteria",
  microsd: "microSD",
  memoria: "Memoria",
  wifi: "Wi-Fi",
  bluetooth: "Bluetooth",
  infrarossi: "Infrarossi",
  grove: "Porta Grove",
  durata: "Prova di durata",
});

export const ESITI = Object.freeze({ va: "va", non_va: "NON VA", saltato: "saltato", da_fare: "non fatto" });

/** Come mostrare le chiavi dei dati misurati (le altre: «_» diventa uno spazio). */
export const ETICHETTE = Object.freeze({
  livello: "livello (%)",
  totale_mb: "totale (MB)",
  scrittura_ms: "scrittura (ms)",
  lettura_ms: "lettura (ms)",
  scrittura_kbs: "scrittura (KB/s)",
  lettura_kbs: "lettura (KB/s)",
  libera_kb: "libera (KB)",
  blocco_max_kb: "blocco più grande (KB)",
  pausa_max_ms: "pausa massima (ms)",
  memoria_min_kb: "memoria minima (KB)",
  memoria_persa_kb: "memoria persa (KB)",
});

export const VERSIONE_MASSIMA = 1;
const PREFISSO = "prova-"; // i rapporti sono /polpo/logs/prova-NNNN.json

export class RapportoNonValido extends Error {}

const oggetto = (x) => x !== null && typeof x === "object" && !Array.isArray(x);

/** Il rapporto (testo o byte) come oggetto, controllato: tipo, versione, passi con id ed esito. */
export function leggiRapporto(dati) {
  let r;
  try {
    r = JSON.parse(typeof dati === "string" ? dati : new TextDecoder("utf-8", { fatal: true }).decode(dati));
  } catch {
    throw new RapportoNonValido("Il file non è un JSON valido.");
  }
  if (!oggetto(r) || r.tipo !== "polpo-prova") throw new RapportoNonValido("Il file non è un rapporto della prova sul vero.");
  if (!Number.isInteger(r.versione) || r.versione < 1) throw new RapportoNonValido("Versione del rapporto mancante.");
  if (r.versione > VERSIONE_MASSIMA) throw new RapportoNonValido("Il rapporto è di una versione più nuova: aggiorna l'app.");
  if (!Array.isArray(r.passi) || !r.passi.every((p) => oggetto(p) && typeof p.id === "string" && typeof p.esito === "string")) {
    throw new RapportoNonValido("I passi del rapporto sono rovinati.");
  }
  return r;
}

function valore(v) {
  if (typeof v === "boolean") return v ? "sì" : "no";
  if (Array.isArray(v)) return v.map(valore).join(", ") || "nessuno";
  if (v === null || v === undefined) return "—";
  return String(v);
}

/** I numeri misurati in un passo: «chiave = valore» separati da virgole, nell'ordine del file. */
export function testoDati(dati) {
  if (!oggetto(dati)) return "";
  return Object.entries(dati).map(([k, v]) => `${ETICHETTE[k] ?? k.replaceAll("_", " ")} = ${valore(v)}`).join(", ");
}

export function riassunto(r) {
  const conta = { va: 0, non_va: 0, saltato: 0, da_fare: 0 };
  for (const p of r.passi) conta[Object.hasOwn(conta, p.esito) ? p.esito : "da_fare"] += 1;
  return `${conta.va} va · ${conta.non_va} non va · ${conta.saltato} saltati · ${conta.da_fare} non fatti`;
}

/** Le righe della tabella: [passo, esito, dati misurati, nota]. */
export function righe(r) {
  return r.passi.map((p) => [PASSI[p.id] ?? p.id, ESITI[p.esito] ?? p.esito, testoDati(p.dati), String(p.nota ?? "")]);
}

const cella = (t) => t.replaceAll("\\", "\\\\").replaceAll("|", "\\|").replaceAll("\n", " ");

/** Il testo in Markdown da incollare in una segnalazione su GitHub (modulo «Prova sul vero»). */
export function testoSegnalazione(r) {
  const out = [
    "### Prova sul vero",
    "",
    `- Scheda: ${valore(r.scheda)}`,
    `- Firmware: ${valore(r.firmware)} (${valore(r.commit)})`,
    `- Avvio numero: ${valore(r.avvio)}, durata della prova: ${valore(r.durata_s)} s`,
    `- Esito: ${riassunto(r)}`,
    "",
    "| Passo | Esito | Dati | Nota |",
    "|---|---|---|---|",
    ...righe(r).map((riga) => "| " + riga.map(cella).join(" | ") + " |"),
    "",
    "<details><summary>Rapporto completo (JSON)</summary>",
    "",
    "```json",
    JSON.stringify(r, null, 2),
    "```",
    "",
    "</details>",
    "",
  ];
  return out.join("\n");
}

/** Tra i nomi dei file di /polpo/logs, il rapporto più recente (numero di avvio più alto). */
export function ultimoRapporto(nomi) {
  const scelti = nomi.filter((n) => n.startsWith(PREFISSO) && n.endsWith(".json") && /^\d+$/.test(n.slice(PREFISSO.length, -5)));
  if (!scelti.length) return null;
  return scelti.reduce((a, b) => (Number(b.slice(PREFISSO.length, -5)) > Number(a.slice(PREFISSO.length, -5)) ? b : a));
}
