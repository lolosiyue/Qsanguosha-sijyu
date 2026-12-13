import { loadTranslations } from "./i18n";
import { loadUiConfig } from "./backdrop";
import { start } from "./ui";
import { loadParty } from "./party";
import { renderHostPage } from "./host-page";

const partyLoad = loadParty();
await loadUiConfig();
const [party] = await Promise.all([partyLoad, loadTranslations()]);
if (/^\/host\/?$/.test(window.location.pathname))
  renderHostPage(party);
else
  start(party);
window.addEventListener("popstate", () => window.location.reload());
