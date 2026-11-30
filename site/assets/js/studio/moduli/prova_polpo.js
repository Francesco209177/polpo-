// La scheda «Rapporto della prova sul vero» del modulo Polpo: apre il rapporto che la prova guidata del Polpo
// (Diagnostica › Prova sul vero) salva in /polpo/logs, lo mostra e prepara il testo per una segnalazione su GitHub.
// Niente rete: il testo si copia o si salva, poi lo incolli tu.
import { h, tabella, sostituisci } from "../ui.js";
import { leggiRapporto, righe, riassunto, testoSegnalazione, ultimoRapporto } from "../protocolli/prova.js";

const CARTELLA = "/polpo/logs";

export function schedaProva(ctx) {
  const vista = h("div", { class: "st-tabella" });
  const testo = h("textarea", { rows: "8", readonly: true, "aria-label": "Testo per la segnalazione", hidden: true, class: "st-log" });
  const azioni = h("div", { class: "btn-row", hidden: true });
  const scelta = h("input", { type: "file", accept: ".json,application/json", hidden: true });
  let nome = "";

  const mostra = (dati, origine) => {
    let r;
    try { r = leggiRapporto(dati); } catch (e) { ctx.avvisa(e.message, "errore"); return; }
    sostituisci(vista,
      h("p", { class: "small" }, `${r.scheda || "?"} · firmware ${r.firmware || "?"} · ${riassunto(r)}`),
      tabella(["Passo", "Esito", "Dati", "Nota"], righe(r)));
    testo.value = testoSegnalazione(r);
    testo.hidden = false;
    azioni.hidden = false;
    nome = origine.replace(/\.json$/i, "") || "prova";
    ctx.avvisa(`Rapporto aperto: ${origine}.`, "ok");
  };

  const dalPolpo = async () => {
    if (!ctx.collegato()) { ctx.avvisa("Collega prima il Polpo (cavo o Bluetooth), oppure apri il file copiato dalla microSD.", "errore"); return; }
    try {
      const d = await ctx.richiesta("fs.list", { path: CARTELLA });
      const ultimo = ultimoRapporto((d.entries || []).filter((e) => !e.dir).map((e) => e.name));
      if (!ultimo) { ctx.avvisa("Sul Polpo non c'è ancora un rapporto: fai la prova in Diagnostica › Prova sul vero.", "avviso"); return; }
      const dati = await ctx.client.leggiFile(`${CARTELLA}/${ultimo}`);
      mostra(dati, ultimo);
    } catch (e) { ctx.avvisa(ctx.testoErrore(e), "errore"); }
  };
  scelta.addEventListener("change", async () => {
    const f = scelta.files && scelta.files[0];
    scelta.value = "";
    if (f) mostra(new Uint8Array(await f.arrayBuffer()), f.name);
  });

  const copia = async () => {
    try {
      await navigator.clipboard.writeText(testo.value);
      ctx.avvisa("Testo copiato: incollalo nella segnalazione «Prova sul vero» su GitHub.", "ok");
    } catch {
      testo.select();
      ctx.avvisa("Il telefono non ha copiato da solo: il testo è selezionato, copialo tu.", "avviso");
    }
  };
  sostituisci(azioni,
    h("button", { type: "button", class: "btn btn-ghost", onclick: copia }, "Copia il testo"),
    h("button", { type: "button", class: "btn btn-ghost", onclick: () => ctx.salvaFile(new Blob([testo.value], { type: "text/markdown" }), `${nome}.md`) }, "Salva il testo (.md)"));

  return ctx.scheda("polpo.prova",
    h("p", { class: "small" }, "La prova guidata del Polpo (Diagnostica › Prova sul vero) salva un rapporto sulla microSD. Qui lo apri e prepari il testo da mandare al progetto: serve a capire cosa funziona su un Cardputer vero."),
    h("div", { class: "btn-row" },
      h("button", { type: "button", class: "btn btn-ghost", onclick: dalPolpo }, "Leggi l'ultimo dal Polpo"),
      h("button", { type: "button", class: "btn btn-ghost", onclick: () => scelta.click() }, "Apri un file…"), scelta),
    vista, testo, azioni);
}
