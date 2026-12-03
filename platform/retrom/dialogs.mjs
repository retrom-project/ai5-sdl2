// Retrom additions: GPL-2.0-or-later.
// Custom in-page <dialog> modal replacing all SDL_Show*MessageBox and native browser dialogs.

const KIND_BUTTONS = {
  0: [{label: "OK", value: 1}],
  1: [{label: "OK", value: 1}, {label: "Cancel", value: 0}],
  2: [{label: "Continue", value: 0}, {label: "Stop", value: 1}],
  3: [{label: "OK", value: 0}],
};

const DIALOG_CSS = [
  "max-width:min(90vw,34rem)",
  "max-height:85vh",
  "overflow:auto",
  "background:#171923",
  "color:#f3f4f6",
  "border:1px solid #4b5563",
  "border-radius:10px",
  "padding:20px 24px",
  "font:15px/1.5 system-ui,sans-serif",
  "box-shadow:0 20px 50px rgba(0,0,0,0.6)",
].join(";");

const PRIMARY_BTN_CSS = [
  "padding:8px 18px",
  "border-radius:6px",
  "background:#2563eb",
  "color:#fff",
  "border:1px solid #3b82f6",
  "font:inherit",
  "cursor:pointer",
].join(";");

const SECONDARY_BTN_CSS = [
  "padding:8px 18px",
  "border-radius:6px",
  "background:#2d3142",
  "color:#e5e7eb",
  "border:1px solid #4b5563",
  "font:inherit",
  "cursor:pointer",
].join(";");

export function createDialogController(doc, resolveChoice, resolveText) {
  let activeDialog = null;
  let activeCancel = null;

  const closeActive = (invokeCancel) => {
    const dialog = activeDialog;
    const cancel = activeCancel;
    activeDialog = null;
    activeCancel = null;
    if (dialog) {
      try {
        if (dialog.open) dialog.close();
      } catch {}
      dialog.remove();
    }
    if (invokeCancel && cancel) {
      cancel();
    }
  };

  const show = (kind, titleText, messageText) => {
    closeActive(true);

    const buttons = KIND_BUTTONS[kind] || KIND_BUTTONS[0];
    const cancelValue = buttons[buttons.length - 1].value;

    const dialog = doc.createElement("dialog");
    dialog.dataset.ai5Dialog = String(kind);
    dialog.style.cssText = DIALOG_CSS;
    const stopPropagation = (event) => {
      event.stopPropagation();
    };
    for (const evType of ["keydown", "keyup", "keypress", "mousedown", "mouseup", "pointerdown", "pointerup", "click"]) {
      dialog.addEventListener(evType, stopPropagation);
    }

    const heading = doc.createElement("h2");
    heading.textContent = titleText || "AI5-SDL2";
    heading.style.cssText = "margin:0 0 12px 0;font-size:17px;font-weight:600;color:#fff";

    const body = doc.createElement("p");
    body.textContent = messageText || "";
    body.style.cssText = "margin:0 0 18px 0;white-space:pre-wrap;word-break:break-word";

    const actions = doc.createElement("div");
    actions.style.cssText = "display:flex;justify-content:flex-end;gap:10px";

    const finish = (val) => {
      closeActive(false);
      resolveChoice?.(val);
    };

    activeDialog = dialog;
    activeCancel = () => resolveChoice?.(cancelValue);

    dialog.addEventListener("cancel", (event) => {
      event.preventDefault();
      finish(cancelValue);
    });

    for (let i = 0; i < buttons.length; i++) {
      const spec = buttons[i];
      const btn = doc.createElement("button");
      btn.type = "button";
      btn.textContent = spec.label;
      btn.dataset.dialogValue = String(spec.value);
      btn.style.cssText = i === 0 ? PRIMARY_BTN_CSS : SECONDARY_BTN_CSS;
      btn.addEventListener("click", () => finish(spec.value));
      actions.append(btn);
    }

    dialog.append(heading, body, actions);
    doc.body.append(dialog);
    if (typeof dialog.showModal === "function") {
      dialog.showModal();
    } else {
      dialog.setAttribute("open", "");
    }
    actions.querySelector("button")?.focus();
  };

  const showTextInput = (titleText, initialText, maxLen) => {
    closeActive(true);

    const dialog = doc.createElement("dialog");
    dialog.dataset.ai5Dialog = "text";
    dialog.style.cssText = DIALOG_CSS;
    const stopPropagation = (event) => {
      event.stopPropagation();
    };
    for (const evType of ["keydown", "keyup", "keypress", "mousedown", "mouseup", "pointerdown", "pointerup", "click"]) {
      dialog.addEventListener(evType, stopPropagation);
    }

    const container = doc.createElement("div");
    container.style.cssText = "margin:0;display:flex;flex-direction:column;gap:14px";

    const heading = doc.createElement("h2");
    heading.textContent = titleText || "Text Input";
    heading.style.cssText = "margin:0;font-size:17px;font-weight:600;color:#fff";

    const input = doc.createElement("input");
    input.type = "text";
    input.value = initialText || "";
    if (maxLen > 0) input.maxLength = maxLen;
    input.style.cssText = [
      "width:100%",
      "box-sizing:border-box",
      "padding:8px 10px",
      "border-radius:6px",
      "border:1px solid #4b5563",
      "background:#0f1117",
      "color:#f3f4f6",
      "font:inherit",
    ].join(";");

    const actions = doc.createElement("div");
    actions.style.cssText = "display:flex;justify-content:flex-end;gap:10px";

    const finish = (accepted, value) => {
      closeActive(false);
      resolveText?.(accepted, value);
    };

    activeDialog = dialog;
    activeCancel = () => resolveText?.(false, "");

    dialog.addEventListener("cancel", (event) => {
      event.preventDefault();
      finish(false, "");
    });

    input.addEventListener("keydown", (event) => {
      if (event.key === "Enter" && !event.isComposing) {
        event.preventDefault();
        finish(true, input.value);
      }
    });

    const okBtn = doc.createElement("button");
    okBtn.type = "button";
    okBtn.textContent = "OK";
    okBtn.style.cssText = PRIMARY_BTN_CSS;
    okBtn.addEventListener("click", () => finish(true, input.value));

    const cancelBtn = doc.createElement("button");
    cancelBtn.type = "button";
    cancelBtn.textContent = "Cancel";
    cancelBtn.style.cssText = SECONDARY_BTN_CSS;
    cancelBtn.addEventListener("click", () => finish(false, ""));

    actions.append(okBtn, cancelBtn);
    container.append(heading, input, actions);
    dialog.append(container);
    doc.body.append(dialog);
    if (typeof dialog.showModal === "function") {
      dialog.showModal();
    } else {
      dialog.setAttribute("open", "");
    }
    input.focus();
    input.select();
  };

  const dispose = () => {
    closeActive(true);
  };

  return {show, showTextInput, dispose};
}
