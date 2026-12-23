// The Elytra layout's mini window. The section builds itself into the Appearance panel, so that settings.html only loads
// this script, and it shows only while the Elytra layout is chosen.

const title = document.createElement("h3");
title.className = "card-title";
title.textContent = "Mini window";

const card = document.createElement("div");
card.className = "card";
card.innerHTML = `
    <div class="card-body">
        <div class="card-group inline-container control-row">
            <label for="elytra-external-links-in-mini-window">Open links from other apps in a mini window</label>
            <input id="elytra-external-links-in-mini-window" type="checkbox" switch />
        </div>
    </div>
`;

const panel = document.querySelector("#tab-appearance");
panel.appendChild(title);
panel.appendChild(card);

const opensExternalLinks = document.querySelector("#elytra-external-links-in-mini-window");
let tabSettings = {};

opensExternalLinks.addEventListener("change", () => {
    tabSettings.openExternalLinksInMiniWindow = opensExternalLinks.checked;
    ladybird.sendMessage("setTabSettings", tabSettings);
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name !== "loadSettings" || !Object.hasOwn(event.detail.data, "tabs")) return;
    tabSettings = event.detail.data.tabs || {};
    const isElytraLayout = tabSettings.sidebarLayout === "elytra";
    title.classList.toggle("hidden", !isElytraLayout);
    card.classList.toggle("hidden", !isElytraLayout);
    opensExternalLinks.checked = tabSettings.openExternalLinksInMiniWindow ?? true;
});
