import {
  CARD_BACK_URL,
  UNKNOWN_CARD_URL,
  assetImg,
  cardFaceUrl,
  cardNumberUrl,
  cardSuitUrl
} from "./assets";
import { cardRecord, tr } from "./i18n";
import { asBool, asNumber, asString, asStringList, isObject, useMode } from "./protocol";
import { el } from "./ui-dom";
import type { UiBind } from "./ui-types";

export function cardNumberText(value: number): string {
  if (value === 1)
    return "A";
  if (value === 11)
    return "J";
  if (value === 12)
    return "Q";
  if (value === 13)
    return "K";
  return value > 0 ? String(value) : "";
}

export function cardObjectName(bind: UiBind, cardId: number): string {
  const card = bind.session.state.card(cardId);
  const catalog = cardRecord(cardId);
  return asString(card?.object_name)
    || asString(card?.card_name)
    || asString(catalog?.object_name);
}

export function cardSuitNumber(bind: UiBind, cardId: number): { suit: string; number: number } {
  const card = bind.session.state.card(cardId);
  const catalog = cardRecord(cardId);
  const suitRaw = card?.suit ?? catalog?.suit;
  const suit = typeof suitRaw === "number"
    ? ["spade", "club", "heart", "diamond"][suitRaw] ?? ""
    : asString(suitRaw);
  return { suit, number: asNumber(card?.number, asNumber(catalog?.number)) };
}

export function cardLabel(bind: UiBind, cardId: number): string {
  const card = bind.session.state.card(cardId);
  const catalog = cardRecord(cardId);
  const raw = asString(card?.object_name)
    || asString(card?.card_name)
    || asString(catalog?.object_name)
    || `#${cardId}`;
  const name = tr(raw);
  const { suit, number } = cardSuitNumber(bind, cardId);
  if (!suit && number <= 0)
    return name;
  return `${name}[${tr(suit)}${cardNumberText(number)}]`;
}

export function visibleSkills(bind: UiBind): { name: string; instanceId: number }[] {
  const { session } = bind;
  const instances = session.state.playerValue(session.state.selfName, "skill_instances");
  if (isObject(instances)) {
    const result: { name: string; instanceId: number }[] = [];
    for (const value of Object.values(instances)) {
      if (!isObject(value) || asBool(value.visible, true) === false)
        continue;
      const name = asString(value.skill_name);
      if (name)
        result.push({ name, instanceId: asNumber(value.instance_id) });
    }
    if (result.length)
      return result;
  }
  return asStringList(session.state.playerValue(session.state.selfName, "skills"))
    .map((name) => ({ name, instanceId: 0 }));
}

export function skillBaseName(skillName: string): string {
  return skillName.replace(/^#/u, "").replace(/&$/u, "");
}

export function renderCard(
  bind: UiBind,
  cardId: number,
  selected: boolean,
  hidden = false,
  hiddenIndex = -1,
  selectable = true,
  dim = false
): HTMLButtonElement {
  const { session, ui } = bind;
  const button = el("button", {
    class: `card${selected ? " selected" : ""}${hidden ? " hidden" : ""}${!selectable && dim ? " disabled" : ""}${!selectable && !dim ? " display" : ""}`
  });
  button.type = "button";
  const objectName = cardObjectName(bind, cardId);
  const label = hidden ? "暗牌" : cardLabel(bind, cardId);
  // Keep selection and visibility states available to keyboard and assistive
  // technology; CSS can then present the same state without guessing.
  button.dataset.cardId = String(cardId);
  button.dataset.cardLabel = label;
  button.setAttribute("aria-label", label);
  button.setAttribute("aria-pressed", selected ? "true" : "false");
  button.setAttribute("aria-disabled", (!selectable).toString());
  button.setAttribute("aria-description", "长按查看牌面");
  button.title = label;
  // Only the art takes the container's card height; the suit and point
  // overlays keep their own CardItem-sized boxes.
  const face = hidden
    ? assetImg([CARD_BACK_URL], CARD_BACK_URL, "card-face")
    : assetImg([cardFaceUrl(objectName)], UNKNOWN_CARD_URL, "card-face");
  const caption = el("span", { class: "card-caption" }, [label]);
  button.append(face, caption);
  if (!hidden) {
    // CardItem paints the suit and point over the art; the caption only
    // stands in for missing art.
    face.addEventListener("load", () => button.classList.toggle("no-art", face.src.endsWith(UNKNOWN_CARD_URL)));
    const { suit, number } = cardSuitNumber(bind, cardId);
    if (number > 0 && number <= 13)
      button.append(assetImg([cardNumberUrl(number, suit === "heart" || suit === "diamond")], "", "card-number"));
    if (cardSuitUrl(suit))
      button.append(assetImg([cardSuitUrl(suit)], "", "card-suit"));
  }
  if (selected)
    button.append(el("span", { class: "card-selected-badge", "aria-hidden": "true" }, ["✓ 已选"]));

  let longPressTimer: ReturnType<typeof setTimeout> | undefined;
  let longPressHandled = false;
  button.addEventListener("pointerdown", () => {
    longPressHandled = false;
    longPressTimer = setTimeout(() => {
      longPressHandled = true;
      button.classList.add("inspecting");
      button.dataset.inspecting = "true";
      button.title = `牌面：${label}`;
    }, 500);
  });
  const clearLongPress = () => {
    if (longPressTimer !== undefined)
      clearTimeout(longPressTimer);
    longPressTimer = undefined;
  };
  button.addEventListener("pointerup", clearLongPress);
  button.addEventListener("pointercancel", clearLongPress);
  button.addEventListener("pointerleave", clearLongPress);
  button.addEventListener("click", (event) => {
    if (longPressHandled) {
      longPressHandled = false;
      event.preventDefault();
      event.stopImmediatePropagation();
      return;
    }
    button.classList.remove("inspecting");
    delete button.dataset.inspecting;
    // Display-only cards remain inspectable, but can never mutate selection.
    if (!selectable)
      return;
    const mode = session.interaction ? useMode(session.interaction.command) : "free";
    const nativeRules = !!session.interaction && bind.rules.supports(session.interaction.command);
    if (nativeRules && !bind.isCardClickable(cardId))
      return;
    if (hidden) {
      ui.selectedCards = [-1];
      ui.hiddenIndex = hiddenIndex;
    } else if (nativeRules && ui.selectedOption) {
      // ViewAs callbacks consume subcards in click order, without duplicate IDs.
      ui.selectedCards = ui.selectedCards.includes(cardId)
        ? ui.selectedCards.filter((id) => id !== cardId)
        : [...ui.selectedCards, cardId];
      ui.selectedPlayers = [];
      ui.hiddenIndex = -1;
    } else if (mode === "play" || mode === "response") {
      ui.selectedCards = ui.selectedCards.includes(cardId) ? [] : [cardId];
      ui.selectedPlayers = [];
      ui.hiddenIndex = -1;
    } else if (ui.selectedCards.includes(cardId)) {
      ui.selectedCards = ui.selectedCards.filter((id) => id !== cardId);
      ui.hiddenIndex = -1;
    } else {
      ui.selectedCards = [...ui.selectedCards, cardId];
      ui.hiddenIndex = -1;
    }
    bind.render();
  });
  return button;
}
