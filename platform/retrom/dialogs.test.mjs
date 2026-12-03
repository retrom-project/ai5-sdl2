import assert from "node:assert/strict";
import test from "node:test";
import {createDialogController} from "./dialogs.mjs";

function makeFakeDoc() {
  const created = [];
  class FakeElement {
    constructor(tag) {
      this.tagName = tag.toUpperCase();
      this.children = [];
      this.listeners = new Map();
      this.dataset = {};
      this.style = {cssText: ""};
      this.open = false;
      this.value = "";
      this.textContent = "";
      this.type = "";
      this.parent = null;
      this.focused = false;
      this.selected = false;
    }
    append(...nodes) {
      for (const n of nodes) {
        n.parent = this;
        this.children.push(n);
      }
    }
    remove() {
      if (this.parent) {
        this.parent.children = this.parent.children.filter((c) => c !== this);
        this.parent = null;
      }
    }
    addEventListener(type, fn) {
      if (!this.listeners.has(type)) this.listeners.set(type, []);
      this.listeners.get(type).push(fn);
    }
    dispatch(type, event = {}) {
      const ev = {
        type,
        stopped: false,
        defaultPrevented: false,
        stopPropagation() { this.stopped = true; },
        preventDefault() { this.defaultPrevented = true; },
        ...event,
      };
      for (const fn of this.listeners.get(type) ?? []) {
        fn(ev);
      }
      return ev;
    }
    showModal() { this.open = true; }
    close() { this.open = false; }
    setAttribute() {}
    focus() { this.focused = true; }
    select() { this.selected = true; }
    findAll(tag) {
      const out = [];
      const walk = (node) => {
        if (node.tagName === tag.toUpperCase()) out.push(node);
        for (const c of node.children) walk(c);
      };
      walk(this);
      return out;
    }
    querySelector(tag) {
      return this.findAll(tag)[0] ?? null;
    }
  }

  const body = new FakeElement("body");
  return {
    body,
    created,
    createElement(tag) {
      const el = new FakeElement(tag);
      created.push(el);
      return el;
    },
  };
}

test("showTextInput avoids <form> submission, supports OK/Enter/Cancel, and stops event propagation", () => {
  const doc = makeFakeDoc();
  const results = [];
  const ctrl = createDialogController(
    doc,
    () => {},
    (accepted, value) => results.push({accepted, value}),
  );

  // 1) OK button click
  ctrl.showTextInput("Direct Name Input", "卓朗", 5);
  assert.equal(doc.created.some((el) => el.tagName === "FORM"), false);
  const dlg1 = doc.body.querySelector("dialog");
  assert.ok(dlg1 && dlg1.open);
  const input1 = dlg1.querySelector("input");
  assert.equal(input1.value, "卓朗");
  assert.equal(input1.maxLength, 5);
  assert.equal(dlg1.dispatch("keydown", {key: "a"}).stopped, true);
  assert.equal(dlg1.dispatch("mousedown").stopped, true);
  input1.value = "小明";
  const buttons1 = dlg1.findAll("button");
  assert.equal(buttons1[0].type, "button");
  buttons1[0].dispatch("click");
  assert.deepEqual(results.pop(), {accepted: true, value: "小明"});
  assert.equal(doc.body.querySelector("dialog"), null);

  // 2) Enter key accepts when not composing, ignores when composing
  ctrl.showTextInput("Direct Name Input", "", 5);
  const dlg2 = doc.body.querySelector("dialog");
  const input2 = dlg2.querySelector("input");
  input2.value = "太郎";
  input2.dispatch("keydown", {key: "Enter", isComposing: true});
  assert.equal(results.length, 0);
  input2.dispatch("keydown", {key: "Enter", isComposing: false});
  assert.deepEqual(results.pop(), {accepted: true, value: "太郎"});

  // 3) Cancel button rejects
  ctrl.showTextInput("Direct Name Input", "卓朗", 5);
  const dlg3 = doc.body.querySelector("dialog");
  dlg3.findAll("button")[1].dispatch("click");
  assert.deepEqual(results.pop(), {accepted: false, value: ""});
});
