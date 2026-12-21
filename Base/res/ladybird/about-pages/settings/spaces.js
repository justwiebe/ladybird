// The Elytra layout's spaces. The section builds itself into the Appearance panel, so that settings.html only loads this
// script, and it shows only while the Elytra layout is chosen.

const COLORS = [
    ["neutral", "Neutral"],
    ["harbor", "Harbor"],
    ["glacier", "Glacier"],
    ["lagoon", "Lagoon"],
    ["moss", "Moss"],
    ["saffron", "Saffron"],
    ["copper", "Copper"],
    ["cherry", "Cherry"],
    ["blossom", "Blossom"],
    ["lavender", "Lavender"],
];

const style = document.createElement("style");
style.textContent = `
    .elytra-space-row {
        display: flex;
        align-items: center;
        gap: 8px;
        padding: 8px 12px;
    }

    .elytra-space-row + .elytra-space-row {
        border-top: 1px solid var(--border-color, rgba(127, 127, 127, 0.2));
    }

    .elytra-space-icon {
        width: 3em;
        text-align: center;
    }

    .elytra-space-name {
        flex: 1;
        min-width: 0;
    }

    .elytra-space-row button svg {
        width: 14px;
        height: 14px;
    }
`;
document.head.appendChild(style);

const title = document.createElement("h3");
title.className = "card-title";
title.textContent = "Spaces";

const card = document.createElement("div");
card.className = "card";
card.innerHTML = `
    <div class="card-body">
        <div class="list-section">
            <div class="list-heading">
                <span id="elytra-spaces-title">Each window of the Elytra layout shows one space: its pinned tabs and
                its tabs of today. The Favorites are the same in every space.</span>
            </div>
            <div id="elytra-spaces" class="boxed-list" aria-labelledby="elytra-spaces-title"></div>
            <div class="list-footer">
                <button id="elytra-new-space" class="link-button">New space</button>
            </div>
        </div>
    </div>
`;

const panel = document.querySelector("#tab-appearance");
panel.appendChild(title);
panel.appendChild(card);

const list = card.querySelector("#elytra-spaces");
const newSpaceButton = card.querySelector("#elytra-new-space");

let isElytraLayout = false;
let spaces = [];

const updateVisibility = () => {
    title.classList.toggle("hidden", !isElytraLayout);
    card.classList.toggle("hidden", !isElytraLayout);
};
updateVisibility();

const iconButton = (svg, label, onClick) => {
    const button = document.createElement("button");
    button.className = "secondary-button";
    button.innerHTML = svg;
    button.title = label;
    button.setAttribute("aria-label", label);
    button.addEventListener("click", onClick);
    return button;
};

const renderSpaces = () => {
    list.replaceChildren();
    spaces.forEach((space, index) => {
        const row = document.createElement("div");
        row.className = "elytra-space-row";

        const icon = document.createElement("input");
        icon.className = "elytra-space-icon";
        icon.type = "text";
        icon.maxLength = 8;
        icon.value = space.icon;
        icon.placeholder = space.displayIcon;
        icon.setAttribute("aria-label", `Icon of ${space.name}`);
        icon.addEventListener("change", () => {
            ladybird.sendMessage("elytraUpdateSpace", { id: space.id, icon: icon.value.trim() });
        });

        const name = document.createElement("input");
        name.className = "elytra-space-name";
        name.type = "text";
        name.value = space.name;
        name.setAttribute("aria-label", "Name of the space");
        name.addEventListener("change", () => {
            const value = name.value.trim();
            if (value.length === 0) {
                name.value = space.name;
                return;
            }
            ladybird.sendMessage("elytraUpdateSpace", { id: space.id, name: value });
        });

        const color = document.createElement("select");
        color.setAttribute("aria-label", `Color of ${space.name}`);
        for (const [value, label] of COLORS) color.add(new Option(label, value, false, value === space.color));
        color.addEventListener("change", () => {
            ladybird.sendMessage("elytraUpdateSpace", { id: space.id, color: color.value });
        });

        const up = iconButton(upwardArrowSVG, `Move ${space.name} up`, () => {
            ladybird.sendMessage("elytraMoveSpace", { id: space.id, index: index - 1 });
        });
        up.disabled = index === 0;

        const down = iconButton(downwardArrowSVG, `Move ${space.name} down`, () => {
            ladybird.sendMessage("elytraMoveSpace", { id: space.id, index: index + 1 });
        });
        down.disabled = index === spaces.length - 1;

        const remove = document.createElement("button");
        remove.className = "secondary-button";
        remove.textContent = "Delete…";
        remove.disabled = spaces.length <= 1;
        remove.addEventListener("click", () => {
            const message =
                `Delete the space “${space.name}”? Its pinned tabs and folders will be deleted, and its open tabs ` +
                "will close. Closed tabs can be reopened from History.";
            if (confirm(message)) ladybird.sendMessage("elytraDeleteSpace", { id: space.id });
        });

        row.append(icon, name, color, up, down, remove);
        list.appendChild(row);
    });
};

newSpaceButton.addEventListener("click", () => {
    const color = COLORS[(spaces.length % (COLORS.length - 1)) + 1][0];
    ladybird.sendMessage("elytraCreateSpace", { name: "New Space", icon: "", color });
});

// NB: The spaces also change from the sidebar, so the list is fetched again whenever the page comes back into view.
const loadSpaces = () => ladybird.sendMessage("elytraLoadSpaces");
document.addEventListener("visibilitychange", () => {
    if (document.visibilityState === "visible") loadSpaces();
});
window.addEventListener("focus", loadSpaces);

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings" && Object.hasOwn(event.detail.data, "tabs")) {
        isElytraLayout = event.detail.data.tabs?.sidebarLayout === "elytra";
        updateVisibility();
        if (isElytraLayout) loadSpaces();
    } else if (event.detail.name === "elytraSpaces") {
        spaces = event.detail.data.available ? event.detail.data.spaces : [];
        renderSpaces();
    }
});
