// The Command Bar of the Elytra layout goes to a section of the settings by its fragment. The page only looks at the
// fragment as it loads, so this goes to the section when the page is already open.
window.addEventListener("hashchange", () => {
    const section = CSS.escape(location.hash.slice(1));
    document.querySelector(`.tab-button[data-tab="${section}"]:not(.active)`)?.click();
});
