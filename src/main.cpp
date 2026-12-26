#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>
#include <Geode/modify/EditorUI.hpp>

using namespace geode::prelude;

// ---------- Data jalur ----------
struct Segment { float len; bool mini; };

struct WavePath {
    bool started = false;
    float x0 = 0.f, y0 = 0.f, offset = 0.f;
    float dir = 1.f;          // arah segmen pertama: +1 naik, -1 turun
    float speed = 300.f;      // hanya kecepatan preview
    float dist = 90.f;        // panjang segmen untuk "+ Titik"
    std::vector<Segment> segs;

    // Wave normal miring 45 derajat (1), mini wave sekitar 63 derajat (2)
    static float slope(Segment const& s) { return s.mini ? 2.f : 1.f; }

    float endX() const {
        float x = x0;
        for (auto const& s : segs) x += s.len;
        return x;
    }

    float yAt(float x) const {
        float cx = x0, y = y0 + offset, d = dir;
        for (auto const& s : segs) {
            if (x <= cx + s.len) return y + d * slope(s) * std::max(0.f, x - cx);
            y += d * slope(s) * s.len;
            cx += s.len;
            d = -d;
        }
        return y;
    }

    std::vector<CCPoint> points() const {
        std::vector<CCPoint> out;
        if (!started) return out;
        float x = x0;
        out.push_back(ccp(x, yAt(x)));
        for (auto const& s : segs) {
            x += s.len;
            out.push_back(ccp(x, yAt(x)));
        }
        return out;
    }

    std::vector<float> pack() const {
        std::vector<float> v { started ? 1.f : 0.f, x0, y0, offset, dir, speed, dist };
        for (auto const& s : segs) {
            v.push_back(s.len);
            v.push_back(s.mini ? 1.f : 0.f);
        }
        return v;
    }

    void unpack(std::vector<float> const& v) {
        if (v.size() < 7) return;
        started = v[0] > .5f;
        x0 = v[1]; y0 = v[2]; offset = v[3]; dir = v[4]; speed = v[5]; dist = v[6];
        segs.clear();
        for (size_t i = 7; i + 1 < v.size(); i += 2)
            segs.push_back({ v[i], v[i + 1] > .5f });
    }
};

// ---------- Warna ----------
static ccColor4F const PANEL  { .05f, .05f, .09f, .82f };
static ccColor4F const BUTTON { .16f, .16f, .24f, .95f };
static ccColor4F const CYAN   { .10f, .85f, .95f, 1.f };
static ccColor4F const PURPLE { .62f, .36f, .98f, 1.f };
static ccColor4F const WHITE  { 1.f, 1.f, 1.f, 1.f };
static ccColor4F const RED    { .95f, .30f, .40f, 1.f };

static void fillRect(CCDrawNode* d, CCRect const& r, ccColor4F const& c) {
    float x = r.origin.x, y = r.origin.y, w = r.size.width, h = r.size.height, k = 5.f;
    CCPoint v[8] = {
        ccp(x + k, y), ccp(x + w - k, y), ccp(x + w, y + k), ccp(x + w, y + h - k),
        ccp(x + w - k, y + h), ccp(x + k, y + h), ccp(x, y + h - k), ccp(x, y + k)
    };
    d->drawPolygon(v, 8, c, 0.f, c);
}

enum Id { B_HEADER, B_HIDE, B_PLACE, B_AUTO, B_START, B_STOP, B_RESET, B_ADD, B_REMOVE, B_MINI, B_DIR, B_SPEED, B_DIST, B_OFFSET, B_COUNT };

class WaveLayer;
static WaveLayer* g_wave = nullptr;

// ---------- UI, preview, dan bot ----------
class WaveLayer : public CCLayer {
public:
    LevelEditorLayer* m_editor = nullptr;
    WavePath m_path;
    bool m_botOn = false;
    bool m_holding = false;

    static WaveLayer* create(LevelEditorLayer* editor) {
        auto ret = new WaveLayer();
        if (ret->setup(editor)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    ~WaveLayer() override {
        if (g_wave == this) g_wave = nullptr;
    }

    void releaseInput() {
        if (!m_holding) return;
        m_holding = false;
        m_editor->handleButton(false, 1, true);
    }

    void resetTracking() {
        m_lastX = -1.f;
        m_step = 1.3f;
    }

    // Dipanggil setiap tick fisika, jadi tidak bergantung pada FPS
    void botTick() {
        if (!m_botOn || m_editor->m_playbackMode != PlaybackMode::Playing) return;
        auto p = m_editor->m_player1;
        if (!p || !p->m_isDart || m_path.segs.empty()) return this->releaseInput();

        float x = p->m_position.x;
        float y = p->m_position.y;
        if (m_lastX >= 0.f && x > m_lastX && x - m_lastX < 30.f) m_step = x - m_lastX;
        m_lastX = x;
        if (x < m_path.x0 || x >= m_path.endX()) return this->releaseInput();

        // Kejar posisi jalur pada tick berikutnya; gravitasi terbalik membalik input
        bool wantUp = m_path.yAt(x + m_step) > y;
        bool hold = wantUp != p->m_isUpsideDown;
        if (hold != m_holding) {
            m_holding = hold;
            m_editor->handleButton(hold, 1, true);
        }
    }

    void registerWithTouchDispatcher() override {
        CCDirector::get()->getTouchDispatcher()->addTargetedDelegate(this, -500, true);
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        if (m_drag != NONE || this->blocked()) return false;
        auto loc = touch->getLocation();
        m_began = loc;

        if (m_hidden) {
            if (!this->chipRect().containsPoint(loc)) return false;
            m_drag = CHIP;
            m_grab = m_chipPos - loc;
            return true;
        }

        auto local = loc - m_panelPos;
        if (CCRect(0, 0, W, H).containsPoint(local)) {
            m_drag = PANELTOUCH;
            for (int i = 0; i < B_COUNT; i++) {
                if (!m_rects[i].containsPoint(local)) continue;
                if (i == B_HEADER) {
                    m_drag = MOVEPANEL;
                    m_grab = m_panelPos - loc;
                } else if (i >= B_SPEED) {
                    m_drag = SLIDER;
                    m_slider = i;
                    this->slide(local.x);
                } else {
                    m_pressed = i;
                }
            }
            return true;
        }

        if (!m_placing || m_editor->m_playbackMode != PlaybackMode::Not) return false;

        auto layer = m_editor->m_objectLayer;
        auto pts = m_path.points();
        for (size_t i = 0; i < pts.size(); i++) {
            if (ccpDistance(layer->convertToWorldSpace(pts[i]), loc) < 22.f) {
                m_drag = HANDLE;
                m_selected = static_cast<int>(i);
                return true;
            }
        }
        // Biarkan toolbar editor dan tombol bagian atas tetap bisa disentuh
        auto win = CCDirector::get()->getWinSize();
        if (loc.y < m_editor->m_editorUI->m_toolbarHeight || loc.y > win.height - 45.f) return false;
        m_drag = NEWPOINT;
        return true;
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        auto loc = touch->getLocation();
        if (m_drag == MOVEPANEL) m_panelPos = this->clampPos(loc + m_grab, W, H);
        else if (m_drag == CHIP) m_chipPos = this->clampPos(loc + m_grab, 70.f, 32.f);
        else if (m_drag == SLIDER) this->slide(loc.x - m_panelPos.x);
        else if (m_drag == HANDLE) this->moveHandle(m_editor->m_objectLayer->convertToNodeSpace(loc));
    }

    void ccTouchEnded(CCTouch* touch, CCEvent*) override {
        auto loc = touch->getLocation();
        bool tap = ccpDistance(loc, m_began) < 10.f;
        if (m_drag == CHIP && tap) m_hidden = false;
        else if (m_drag == NEWPOINT && tap) this->tapPoint(m_editor->m_objectLayer->convertToNodeSpace(loc));
        else if (m_drag == PANELTOUCH && m_pressed >= 0 && m_rects[m_pressed].containsPoint(loc - m_panelPos))
            this->press(m_pressed);
        this->endTouch();
    }

    void ccTouchCancelled(CCTouch*, CCEvent*) override { this->endTouch(); }

    void update(float dt) override {
        // Lepas input jika playtest dijeda atau dihentikan
        if (m_editor->m_playbackMode != PlaybackMode::Playing) this->releaseInput();

        float len = m_path.endX() - m_path.x0;
        if (len > 0.f) m_time = std::fmod(m_time + dt * m_path.speed, len);
        else m_time = 0.f;

        float goal = m_botOn ? 1.f : 0.f;
        float goal2 = m_placing ? 1.f : 0.f;
        m_knobAuto += (goal - m_knobAuto) * std::min(1.f, dt * 14.f);
        m_knobPlace += (goal2 - m_knobPlace) * std::min(1.f, dt * 14.f);

        this->drawWorld();
        this->drawPanel();
    }

private:
    enum Drag { NONE, PANELTOUCH, MOVEPANEL, CHIP, SLIDER, HANDLE, NEWPOINT };
    static constexpr float W = 216.f, H = 232.f;

    CCDrawNode* m_world = nullptr;
    CCDrawNode* m_ui = nullptr;
    CCLabelBMFont* m_labels[B_COUNT] {};
    CCLabelBMFont* m_status = nullptr;
    CCLabelBMFont* m_chip = nullptr;
    CCRect m_rects[B_COUNT];
    CCPoint m_panelPos, m_chipPos, m_began, m_grab;
    Drag m_drag = NONE;
    int m_pressed = -1, m_slider = -1, m_selected = -1;
    bool m_placing = false, m_hidden = true, m_newMini = false;
    float m_time = 0.f, m_lastX = -1.f, m_step = 1.3f, m_knobAuto = 0.f, m_knobPlace = 0.f;

    std::string key() const {
        return "path-" + std::string(m_editor->m_level->m_levelName);
    }

    void save() { Mod::get()->setSavedValue(this->key(), m_path.pack()); }

    CCLabelBMFont* label(float scale) {
        auto l = CCLabelBMFont::create("", "bigFont.fnt");
        l->setScale(scale);
        this->addChild(l, 2);
        return l;
    }

    bool setup(LevelEditorLayer* editor) {
        if (!CCLayer::init()) return false;
        m_editor = editor;
        m_path.unpack(Mod::get()->getSavedValue<std::vector<float>>(this->key(), {}));

        m_world = CCDrawNode::create();
        editor->m_objectLayer->addChild(m_world, 10000);
        m_ui = CCDrawNode::create();
        this->addChild(m_ui, 1);
        for (auto& l : m_labels) l = this->label(.32f);
        m_status = this->label(.34f);
        m_chip = this->label(.38f);

        auto win = CCDirector::get()->getWinSize();
        m_panelPos = ccp(win.width - W - 50.f, win.height - H - 40.f);
        m_panelPos = this->clampPos(m_panelPos, W, H);
        m_chipPos = ccp(win.width - 130.f, win.height - 80.f);

        m_rects[B_HEADER] = CCRect(0, H - 30, W - 36, 30);
        m_rects[B_HIDE]   = CCRect(W - 34, H - 29, 30, 27);
        m_rects[B_PLACE]  = CCRect(6, 150, 100, 30);
        m_rects[B_AUTO]   = CCRect(110, 150, 100, 30);
        m_rects[B_START]  = CCRect(6, 116, 66, 30);
        m_rects[B_STOP]   = CCRect(75, 116, 66, 30);
        m_rects[B_RESET]  = CCRect(144, 116, 66, 30);
        m_rects[B_ADD]    = CCRect(6, 82, 49, 30);
        m_rects[B_REMOVE] = CCRect(58, 82, 49, 30);
        m_rects[B_MINI]   = CCRect(110, 82, 49, 30);
        m_rects[B_DIR]    = CCRect(162, 82, 48, 30);
        m_rects[B_SPEED]  = CCRect(6, 54, 204, 25);
        m_rects[B_DIST]   = CCRect(6, 28, 204, 25);
        m_rects[B_OFFSET] = CCRect(6, 2, 204, 25);

        g_wave = this;
        this->setTouchEnabled(true);
        this->scheduleUpdate();
        return true;
    }

    bool blocked() {
        auto scene = CCScene::get();
        return !this->isVisible()
            || scene->getChildByType<FLAlertLayer>(0)
            || scene->getChildByType<EditorPauseLayer>(0)
            || m_editor->getChildByType<EditorPauseLayer>(0);
    }

    CCPoint clampPos(CCPoint p, float w, float h) {
        auto win = CCDirector::get()->getWinSize();
        return ccp(std::clamp(p.x, 0.f, win.width - w), std::clamp(p.y, 0.f, std::max(0.f, win.height - h)));
    }

    CCRect chipRect() { return CCRect(m_chipPos.x, m_chipPos.y, 70, 32); }

    void endTouch() {
        if (m_drag == HANDLE || m_drag == SLIDER) this->save();
        m_drag = NONE;
        m_pressed = -1;
    }

    void slide(float localX) {
        float t = std::clamp((localX - 90.f) / 112.f, 0.f, 1.f);
        if (m_slider == B_SPEED) m_path.speed = 60.f + t * 540.f;
        if (m_slider == B_DIST) m_path.dist = 30.f + std::round(t * 18.f) * 15.f;
        if (m_slider == B_OFFSET) m_path.offset = -150.f + std::round(t * 60.f) * 5.f;
    }

    void tapPoint(CCPoint p) {
        if (!m_path.started) {
            m_path.started = true;
            m_path.x0 = p.x;
            m_path.y0 = p.y - m_path.offset;
            m_selected = 0;
        } else {
            float len = p.x - m_path.endX();
            if (len < 10.f) return;
            m_path.segs.push_back({ len, m_newMini });
            m_selected = static_cast<int>(m_path.segs.size());
        }
        this->save();
    }

    // Titik hanya digeser horizontal agar sudut tetap bisa diikuti wave.
    // Titik awal (indeks 0) menggeser seluruh jalur.
    void moveHandle(CCPoint p) {
        if (m_selected == 0) {
            m_path.x0 = p.x;
            m_path.y0 = p.y - m_path.offset;
            return;
        }
        int n = static_cast<int>(m_path.segs.size());
        if (m_selected < 1 || m_selected > n) return;
        float prev = m_path.x0;
        for (int i = 0; i < m_selected - 1; i++) prev += m_path.segs[i].len;
        auto& a = m_path.segs[m_selected - 1];
        if (m_selected < n) {
            auto& b = m_path.segs[m_selected];
            float total = a.len + b.len;
            a.len = std::clamp(p.x - prev, 10.f, std::max(10.f, total - 10.f));
            b.len = std::max(10.f, total - a.len);
        } else {
            a.len = std::max(10.f, p.x - prev);
        }
    }

    void press(int id) {
        auto ui = m_editor->m_editorUI;
        switch (id) {
            case B_HIDE: m_hidden = true; m_placing = false; break;
            case B_PLACE: m_placing = !m_placing; break;
            case B_AUTO:
                m_botOn = !m_botOn;
                if (!m_botOn) this->releaseInput();
                break;
            case B_START:
                if (m_path.segs.empty()) {
                    Notification::create("Buat minimal 2 titik dulu", NotificationIcon::Warning)->show();
                    break;
                }
                m_botOn = true;
                m_placing = false;
                if (m_editor->m_playbackMode != PlaybackMode::Playing) ui->onPlaytest(nullptr);
                break;
            case B_STOP:   // bot mati, playtest tetap jalan (ambil alih manual)
                m_botOn = false;
                this->releaseInput();
                break;
            case B_RESET:  // bot mati, playtest berhenti, preview diulang
                m_botOn = false;
                this->releaseInput();
                if (m_editor->m_playbackMode != PlaybackMode::Not) ui->onStopPlaytest(nullptr);
                m_time = 0.f;
                break;
            case B_ADD:
                if (!m_path.started) {
                    auto win = CCDirector::get()->getWinSize();
                    this->tapPoint(m_editor->m_objectLayer->convertToNodeSpace(ccp(win.width / 3, win.height / 2)));
                } else {
                    m_path.segs.push_back({ m_path.dist, m_newMini });
                    m_selected = static_cast<int>(m_path.segs.size());
                }
                break;
            case B_REMOVE:
                if (!m_path.segs.empty()) m_path.segs.pop_back();
                else m_path.started = false;
                m_selected = -1;
                break;
            case B_MINI:   // ubah segmen sebelum titik terpilih, dan default segmen baru
                if (m_selected >= 1 && m_selected <= static_cast<int>(m_path.segs.size())) {
                    auto& s = m_path.segs[m_selected - 1];
                    s.mini = !s.mini;
                    m_newMini = s.mini;
                } else {
                    m_newMini = !m_newMini;
                }
                break;
            case B_DIR: m_path.dir = -m_path.dir; break;
        }
        this->save();
    }

    void drawWorld() {
        m_world->clear();
        auto pts = m_path.points();
        if (pts.empty()) return;
        bool editing = m_editor->m_playbackMode == PlaybackMode::Not;
        for (size_t i = 1; i < pts.size(); i++)
            m_world->drawSegment(pts[i - 1], pts[i], 1.5f, m_path.segs[i - 1].mini ? PURPLE : CYAN);
        if (!editing) return;
        if (m_placing) {
            for (size_t i = 0; i < pts.size(); i++)
                m_world->drawDot(pts[i], 7.f, static_cast<int>(i) == m_selected ? WHITE : PURPLE);
        }
        if (!m_path.segs.empty()) {
            // Blok virtual: hanya gambar, bukan GameObject, jadi tanpa collision
            float x = m_path.x0 + m_time;
            float y = m_path.yAt(x);
            fillRect(m_world, CCRect(x - 10, y - 10, 20, 20), ccColor4F { .1f, .85f, .95f, .75f });
        }
    }

    void set(CCLabelBMFont* l, std::string const& text, CCPoint pos, float scale = .32f) {
        l->setString(text.c_str());
        l->setPosition(pos);
        l->setScale(scale);
        l->setVisible(true);
    }

    void drawPanel() {
        m_ui->clear();
        for (auto l : m_labels) l->setVisible(false);
        m_status->setVisible(false);
        m_chip->setVisible(false);

        if (m_hidden) {
            fillRect(m_ui, this->chipRect(), PANEL);
            m_ui->drawDot(m_chipPos + ccp(12, 16), 4.f, m_botOn ? CYAN : RED);
            this->set(m_chip, "WAVE", m_chipPos + ccp(42, 16), .38f);
            return;
        }

        auto o = m_panelPos;
        auto at = [&](CCRect r) { r.origin = r.origin + o; return r; };
        auto mid = [&](CCRect r) { return o + ccp(r.getMidX(), r.getMidY()); };

        fillRect(m_ui, at(CCRect(0, 0, W, H)), PANEL);
        m_ui->drawSegment(o + ccp(8, H - 31), o + ccp(W - 8, H - 31), 1.f, PURPLE);
        this->set(m_labels[B_HEADER], "WAVE UTILITY", o + ccp(72, H - 15), .4f);
        fillRect(m_ui, at(m_rects[B_HIDE]), BUTTON);
        this->set(m_labels[B_HIDE], "-", mid(m_rects[B_HIDE]), .5f);

        this->set(m_status, m_botOn ? "BOT ACTIVE" : "BOT OFF", o + ccp(W / 2, 190));
        m_status->setColor(m_botOn ? ccColor3B { 40, 230, 245 } : ccColor3B { 245, 90, 110 });

        auto toggle = [&](int id, char const* text, float k) {
            auto r = m_rects[id];
            fillRect(m_ui, at(r), BUTTON);
            auto a = o + ccp(r.getMinX() + 10, r.getMidY());
            m_ui->drawSegment(a, a + ccp(14, 0), 6.f, k > .5f ? PURPLE : ccColor4F { .35f, .35f, .4f, 1.f });
            m_ui->drawDot(a + ccp(14 * k, 0), 6.f, k > .5f ? CYAN : WHITE);
            this->set(m_labels[id], text, o + ccp(r.getMinX() + 65, r.getMidY()), .27f);
        };
        toggle(B_PLACE, "Wave Path", m_knobPlace);
        toggle(B_AUTO, "Auto Wave", m_knobAuto);

        auto button = [&](int id, char const* text, bool on = false) {
            fillRect(m_ui, at(m_rects[id]), on || m_pressed == id ? PURPLE : BUTTON);
            this->set(m_labels[id], text, mid(m_rects[id]), .3f);
        };
        bool mini = m_newMini;
        if (m_selected >= 1 && m_selected <= static_cast<int>(m_path.segs.size()))
            mini = m_path.segs[m_selected - 1].mini;
        button(B_START, "Start");
        button(B_STOP, "Stop");
        button(B_RESET, "Reset");
        button(B_ADD, "+ Titik");
        button(B_REMOVE, "- Titik");
        button(B_MINI, "Mini", mini);
        button(B_DIR, m_path.dir > 0 ? "Naik" : "Turun");

        auto slider = [&](int id, char const* name, float value, float t) {
            float y = m_rects[id].getMidY();
            auto a = o + ccp(90, y);
            m_ui->drawSegment(a, a + ccp(112, 0), 2.f, BUTTON);
            m_ui->drawSegment(a, a + ccp(112 * t, 0), 2.f, CYAN);
            m_ui->drawDot(a + ccp(112 * t, 0), 7.f, PURPLE);
            this->set(m_labels[id], fmt::format("{} {:.0f}", name, value), o + ccp(42, y), .26f);
        };
        slider(B_SPEED, "Preview", m_path.speed, (m_path.speed - 60.f) / 540.f);
        slider(B_DIST, "Jarak", m_path.dist, (m_path.dist - 30.f) / 270.f);
        slider(B_OFFSET, "Offset", m_path.offset, (m_path.offset + 150.f) / 300.f);
    }
};

// ---------- Hook ----------
class $modify(GJBaseGameLayer) {
    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (g_wave && static_cast<GJBaseGameLayer*>(g_wave->m_editor) == this) g_wave->botTick();
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }
};

class $modify(LevelEditorLayer) {
    void onPlaytest() {
        if (g_wave) {
            g_wave->releaseInput();
            g_wave->resetTracking();
        }
        LevelEditorLayer::onPlaytest();
    }

    void onStopPlaytest() {
        if (g_wave) g_wave->releaseInput();
        LevelEditorLayer::onStopPlaytest();
    }
};

class $modify(EditorUI) {
    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer)) return false;
        if (auto wave = WaveLayer::create(editorLayer)) this->addChild(wave, 100);
        return true;
    }
};
