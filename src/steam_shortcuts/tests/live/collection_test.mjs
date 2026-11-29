// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Runs the collection scripts the live writer sends against a fake of Steam's collectionStore
// and appStore, modeled on Steam's own CCollection / CCollectionStore (Save rebuilds the app set
// from the manually added apps; saving a new collection deletes every user collection Steam
// matches by name). No Steam needed:
//   node collection_test.mjs <JiNX-steam-shortcut-probe>

import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const probe = process.argv[2];
if (!probe) {
    console.error("usage: node collection_test.mjs <JiNX-steam-shortcut-probe>");
    process.exit(2);
}
const dir = mkdtempSync(join(tmpdir(), "JiNX-collection-"));
execFileSync(probe, ["scripts", dir]);
const script = (name) => readFileSync(join(dir, name), "utf8");

const A = 2147483649, B = 2147483650, C = 2147483651, D = 2147483653, USER = 440;
const NAME = "Nintendo Switch";

class FakeCollection {
    constructor(store, id, name, filter) {
        this.store = store;
        this.m_strId = id;
        this.m_strName = name;
        this.m_filter = filter;
        this.m_setAddedManually = new Set();
        this.m_setApps = new Set();
    }
    get id() { return this.m_strId; }
    get displayName() { return this.m_strName; }
    get bIsDynamic() { return !!this.m_filter; }
    get apps() { return this.m_setApps; }
    get allApps() { return [...this.m_setApps].map((id) => this.store.app.GetAppOverviewByAppID(id)).filter(Boolean); }
    get internalAddedList() { return this.m_setAddedManually; }
    AsDragDropCollection() { return this; }
    UpdateAllApps() {
        if (!this.bIsDynamic) this.m_setApps = new Set(this.m_setAddedManually);
    }
    async Save() {
        this.UpdateAllApps();
        await this.store.SaveCollection(this);
    }
    AddApps(rgApps) {
        for (const r of rgApps) this.m_setAddedManually.add(r.appid);
        this.Save();
    }
    RemoveApps(rgApps) {
        for (const r of rgApps) this.m_setAddedManually.delete(r.appid);
        this.Save();
    }
}

class FakeStore {
    constructor(overviewIds) {
        this.overviews = new Map(overviewIds.map((id) => [id, { appid: id, display_name: `App ${id}` }]));
        this.app = { GetAppOverviewByAppID: (id) => this.overviews.get(id) };
        this.cols = new Map();
        this.deleted = [];
        this.saves = 0;
        this.next = 0;
    }
    same(a, b) { return a.localeCompare(b, undefined, { sensitivity: "base" }) === 0; }
    get userCollections() { return [...this.cols.values()]; }
    GetUserCollectionsByName(name) { return this.userCollections.filter((c) => this.same(name, c.displayName)); }
    GetCollection(id) { return this.cols.get(id) || null; }
    NewUnsavedCollection(name, filter, rgApps) {
        const c = new FakeCollection(this, `uc-${++this.next}`, name, filter);
        for (const a of rgApps) c.m_setAddedManually.add(a.appid);
        c.UpdateAllApps();
        return c;
    }
    async SaveCollection(c) {
        if (!this.cols.has(c.id)) {
            for (const other of this.GetUserCollectionsByName(c.displayName)) {
                this.deleted.push(other.id);
                this.cols.delete(other.id);
            }
        }
        this.cols.set(c.id, c);
        ++this.saves;
    }
    Add(id, name, apps, filter) {
        const c = new FakeCollection(this, id, name, filter);
        for (const a of apps) c.m_setAddedManually.add(a);
        c.UpdateAllApps();
        this.cols.set(id, c);
        return c;
    }
}

async function run(store, name) {
    globalThis.window = { SteamClient: { Apps: {} }, collectionStore: store, appStore: store.app };
    return await (0, eval)(script(name));
}

let failures = 0;
function check(ok, what) {
    if (!ok) {
        console.error(`FAIL: ${what}`);
        ++failures;
    }
}
const sorted = (set) => [...set].sort((x, y) => x - y).join(",");

// 1: no collection yet: one static collection with both, then nothing more to do
{
    const s = new FakeStore([A, B]);
    const r = await run(s, "collection_ensure.js");
    check(r.created && r.id.startsWith("uc-") && r.added === 2 && r.missing.length === 0, `create: ${JSON.stringify(r)}`);
    check(s.cols.size === 1 && sorted(s.GetCollection(r.id).apps) === sorted([A, B]), "create: apps");
    check(!s.GetCollection(r.id).bIsDynamic, "create: static");
    const saves = s.saves;
    const again = await run(s, "collection_ensure.js");
    check(!again.created && again.id === r.id && again.added === 0 && again.removed === 0, `again: ${JSON.stringify(again)}`);
    check(s.saves === saves && s.cols.size === 1, "again: no save, no second collection");

    // The user deleted it: made again on the next sync
    s.cols.delete(r.id);
    const back = await run(s, "collection_ensure.js");
    check(back.created && back.id !== r.id && s.cols.size === 1, `made again: ${JSON.stringify(back)}`);

    const found = await run(s, "collection_find.js");
    check(found && found.id === back.id && found.apps === 2 && found.dynamic === false, `find: ${JSON.stringify(found)}`);
}

// 2: the one Steam ROM Manager made is used; the user's own app stays, our removed one goes
//    (its shortcut is gone, so it has no overview any more)
{
    const s = new FakeStore([A, B, USER]);
    const srm = s.Add("srm-TmludGVuZG8gU3dpdGNo", NAME, [USER, C]);
    const r = await run(s, "collection_ensure.js");
    check(!r.created && r.id === srm.id && r.added === 2 && r.removed === 1 && r.missing.length === 0, `srm: ${JSON.stringify(r)}`);
    check(sorted(srm.apps) === sorted([USER, A, B]), `srm: apps ${sorted(srm.apps)}`);
    check(s.cols.size === 1 && s.deleted.length === 0, "srm: no second collection, nothing deleted");
}

// 3: the same name in other letter case is Steam's same name: used, never replaced
{
    const s = new FakeStore([A, B, USER]);
    const own = s.Add("uc-own", "nintendo switch", [USER]);
    const r = await run(s, "collection_ensure.js");
    check(!r.created && r.id === "uc-own" && s.cols.size === 1 && s.deleted.length === 0, `case: ${JSON.stringify(r)}`);
    check(sorted(own.apps) === sorted([USER, A, B]), "case: apps");
    // An exact, static one wins over it
    const exact = s.Add("uc-exact", NAME, []);
    const r2 = await run(s, "collection_ensure.js");
    check(r2.id === "uc-exact" && sorted(exact.apps) === sorted([A, B]), `exact first: ${JSON.stringify(r2)}`);
}

// 4: a dynamic collection of that name is left alone, and no second one is made
{
    const s = new FakeStore([A, B]);
    s.Add("uc-dyn", NAME, [], { filterGroups: [] });
    let error = "";
    try {
        await run(s, "collection_ensure.js");
    } catch (e) {
        error = String(e && e.message);
    }
    check(error.includes("dynamic"), `dynamic: ${error}`);
    check(s.cols.size === 1 && s.saves === 0, "dynamic: untouched");
}

// 5: a shortcut added a moment ago: its overview is waited for (bounded)
{
    const s = new FakeStore([A]);
    setTimeout(() => s.overviews.set(D, { appid: D }), 120);
    const r = await run(s, "collection_ensure_late.js");
    check(r.created && r.missing.length === 0 && sorted(s.GetCollection(r.id).apps) === sorted([A, D]), `late: ${JSON.stringify(r)}`);

    const t = new FakeStore([A]);
    const start = Date.now();
    const r2 = await run(t, "collection_ensure_late.js");
    const took = Date.now() - start;
    check(r2.created && r2.missing.length === 1 && r2.missing[0] === D, `never: ${JSON.stringify(r2)}`);
    check(took >= 250 && took < 2000, `never: waited ${took} ms`);
    check(sorted(t.GetCollection(r2.id).apps) === sorted([A]), "never: the others are in");
}

// 6: a Steam whose appStore has only its map of overviews
{
    const s = new FakeStore([A, B]);
    s.app = { m_mapApps: s.overviews };
    const r = await run(s, "collection_ensure.js");
    check(r.created && r.missing.length === 0 && sorted(s.GetCollection(r.id).apps) === sorted([A, B]), `map only: ${JSON.stringify(r)}`);
}

rmSync(dir, { recursive: true, force: true });
if (failures) {
    console.error(`${failures} check(s) failed`);
    process.exit(1);
}
console.log("steam_shortcuts collection script tests: all passed");
