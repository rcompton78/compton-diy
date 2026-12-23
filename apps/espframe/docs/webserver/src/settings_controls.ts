  function appendCards(parent, cards) {
    cards.forEach(function (card) {
      if (card) parent.appendChild(card);
    });
  }

  function settingsCardRenderers() {
    return {
      makeConnectionCard: makeConnectionCard,
      makeFrequencyCard: makeFrequencyCard,
      makePhotoSourceCard: makePhotoSourceCard,
      makeAdvancedFiltersCard: makeAdvancedFiltersCard,
      makeLayoutCard: makeLayoutCard,
      makeMetadataCard: makeMetadataCard,
      makeScreenBrightnessCard: makeScreenBrightnessCard,
      makeScreenToneCard: makeScreenToneCard,
      makeNightScheduleCard: makeNightScheduleCard,
      makeRotationCard: makeRotationCard,
      makeClockCard: makeClockCard,
      makeFirmwareCard: makeFirmwareCard,
      makeWifiCard: makeWifiCard,
      makeDeviceRebootCard: makeDeviceRebootCard,
      makeDeveloperCard: makeDeveloperCard,
      makeBackupCard: makeBackupCard
    };
  }

  // True while the settings cards (not the startup wizard) are on the page.
  var settingsShown = false;
  // The card element on the page for each WEB_UI_CARDS id.
  var settingsCardElements: Record<string, HTMLElement> = {};

  function renderSettingsCardsForTab(tabId) {
    var renderers = settingsCardRenderers();
    if (!Array.isArray(WEB_UI_CARDS) || !WEB_UI_CARDS.length) return [];
    return WEB_UI_CARDS.filter(function (card) {
      return card && card.tab === tabId;
    }).map(function (card) {
      var renderer = renderers[card.function];
      var cardElement = renderer ? renderer() : null;
      if (cardElement) settingsCardElements[card.id] = cardElement;
      return cardElement;
    });
  }

  // --- Refreshing single cards ---
  // Live updates redraw only the cards that show a changed value, in place and
  // without the fade, so the page never flashes, scrolls or closes a card.

  var CARD_REFRESH_DELAY_MS = 100;
  // Longer than the delay before a card saves an edit (up to 600 ms), so a
  // refresh can't redraw it with the old value. A save that only updates S once
  // the frame confirms it must hold its card with holdSettingsCard() instead.
  var CARD_REFRESH_AFTER_EDIT_MS = 1000;
  var pendingCardRefreshes: Record<string, boolean> = {};
  var cardRefreshTimer = null;
  var lastEditEndedAt = 0;
  var heldSettingsCards: Record<string, number> = {};

  // Puts off refreshes of a card until its save has settled and the result has
  // been on the page for a few seconds.
  function holdSettingsCard<T>(id: string, save: Promise<T>): Promise<T> {
    heldSettingsCards[id] = (heldSettingsCards[id] || 0) + 1;
    function release() {
      setTimeout(function () { heldSettingsCards[id] -= 1; }, 3000);
    }
    save.then(release, release);
    return save;
  }

  function settingsCardIdsForStateKey(key: string): string[] {
    var ids = WEB_UI_CARDS.filter(function (card) {
      return [card.settings, card.staticEntities, card.manualEntities].some(function (keys) {
        return Array.isArray(keys) && keys.indexOf(key) !== -1;
      });
    }).map(function (card) { return card.id; });
    // Layout disables Portrait Pairing while the screen is in portrait.
    if (key === "screen_rotation") ids.push("layout");
    return ids;
  }

  function queueSettingsCardRefresh(cardIds: string[]) {
    if (!settingsShown || !cardIds.length) return;
    cardIds.forEach(function (id) { pendingCardRefreshes[id] = true; });
    if (!cardRefreshTimer) cardRefreshTimer = setTimeout(flushSettingsCardRefreshes, CARD_REFRESH_DELAY_MS);
  }

  function refreshAllSettingsCards() {
    queueSettingsCardRefresh(Object.keys(settingsCardElements));
  }

  function flushSettingsCardRefreshes() {
    cardRefreshTimer = null;
    var editWait = lastEditEndedAt + CARD_REFRESH_AFTER_EDIT_MS - Date.now();
    if (editWait > 0) {
      cardRefreshTimer = setTimeout(flushSettingsCardRefreshes, editWait);
      return;
    }
    Object.keys(pendingCardRefreshes).forEach(function (id) {
      // A card being edited or saved stays pending until that's over.
      if (heldSettingsCards[id] || isEditingSetting(settingsCardElements[id])) return;
      delete pendingCardRefreshes[id];
      refreshSettingsCard(id);
    });
    if (Object.keys(pendingCardRefreshes).length)
      cardRefreshTimer = setTimeout(flushSettingsCardRefreshes, CARD_REFRESH_AFTER_EDIT_MS);
  }

  function refreshSettingsCard(id: string) {
    var current = settingsCardElements[id];
    var spec = WEB_UI_CARDS.filter(function (card) { return card.id === id; })[0];
    var renderer = spec && settingsCardRenderers()[spec.function];
    var next: HTMLElement | null = current && renderer ? renderer() : null;
    if (!next) return;
    next.classList.toggle("collapsed", current.classList.contains("collapsed"));
    var currentDetails = current.querySelectorAll("details");
    next.querySelectorAll("details").forEach(function (details, index) {
      if (currentDetails[index]) details.open = currentDetails[index].open;
    });
    settingsCardElements[id] = next;
    current.replaceWith(next);
  }

  function clearSettingsCards() {
    settingsShown = false;
    settingsCardElements = {};
    pendingCardRefreshes = {};
    clearTimeout(cardRefreshTimer);
    cardRefreshTimer = null;
  }

  // Draws every card from scratch, with the fade-in. Only for first showing the
  // settings; use queueSettingsCardRefresh() once they're on the page.
  function renderSettings() {
    clearSettingsCards();
    settingsShown = true;
    app.replaceChildren();
    immichApp.replaceChildren();
    var immichWrap = el("div", "fade-in");
    var wrap = el("div", "fade-in");

    var immichCards = renderSettingsCardsForTab("immich");
    var settingsCards = renderSettingsCardsForTab("settings");
    if (!immichCards.length) immichCards = [
      makeConnectionCard(),
      makeFrequencyCard(),
      makePhotoSourceCard(),
      makeAdvancedFiltersCard(),
      makeLayoutCard(),
      makeMetadataCard()
    ];
    appendCards(immichWrap, immichCards);
    immichApp.appendChild(immichWrap);

    if (!settingsCards.length) settingsCards = [
      makeScreenBrightnessCard(),
      makeScreenToneCard(),
      makeNightScheduleCard(),
      makeRotationCard(),
      makeClockCard(),
      makeFirmwareCard(),
      makeWifiCard(),
      makeDeveloperCard(),
      makeBackupCard(),
      makeDeviceRebootCard()
    ];
    appendCards(wrap, settingsCards);
    app.appendChild(wrap);
  }
