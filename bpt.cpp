// File-storage B+ Tree key-value database.
// Key = (index string, value int) composite; records sorted by (index, value).
// "find index" returns all values for that index in ascending order (null if none).
// State is persisted to "bpt.dat" (fixed-size pages) so runs can continue.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <climits>
#include <string>
#include <vector>
#include <unordered_map>

using std::string;
using std::vector;

const int PAGE_SIZE = 4096;
const int KEY_LEN = 64;
const int MAX_LEAF = 59;
const int MIN_LEAF = 30;
const int MAX_INTERNAL = 55;
const int MIN_INTERNAL = 27;
const char* DB_FILE = "bpt.dat";

struct Record {
    char idx[KEY_LEN];
    uint8_t ilen;
    int32_t value;
};

static int rec_cmp(const Record& a, const Record& b) {
    int m = a.ilen < b.ilen ? a.ilen : b.ilen;
    int c = memcmp(a.idx, b.idx, m);
    if (c != 0) return c < 0 ? -1 : 1;
    if (a.ilen != b.ilen) return a.ilen < b.ilen ? -1 : 1;
    if (a.value != b.value) return a.value < b.value ? -1 : 1;
    return 0;
}

static int cmp_idx(const char* a, uint8_t al, const char* b, uint8_t bl) {
    int m = al < bl ? al : bl;
    int c = memcmp(a, b, m);
    if (c != 0) return c < 0 ? -1 : 1;
    if (al != bl) return al < bl ? -1 : 1;
    return 0;
}

struct Node {
    bool is_leaf;
    explicit Node(bool l): is_leaf(l) {}
    virtual ~Node() {}
};

struct LeafNode : Node {
    vector<Record> recs;
    LeafNode* next;
    LeafNode(): Node(true), next(nullptr) {}
};

struct InternalNode : Node {
    vector<Record> keys;
    vector<Node*> children;
    InternalNode(): Node(false) {}
};

static void pack_rec(char* d, const Record& r) {
    d[0] = (char)r.ilen;
    memcpy(d + 1, r.idx, r.ilen);
    int32_t v = r.value;
    memcpy(d + 1 + KEY_LEN, &v, 4);
}
static void unpack_rec(const char* d, Record& r) {
    r.ilen = (uint8_t)d[0];
    memcpy(r.idx, d + 1, r.ilen);
    memcpy(&r.value, d + 1 + KEY_LEN, 4);
}

static void append_int(string& out, int32_t v) {
    if (v < 0) { out += '-'; }
    uint32_t uv = (v < 0) ? (uint32_t)(-(int64_t)v) : (uint32_t)v;
    char rev[12];
    int rl = 0;
    if (uv == 0) rev[rl++] = '0';
    while (uv) { rev[rl++] = (char)('0' + (uv % 10)); uv /= 10; }
    for (int i = rl - 1; i >= 0; i--) out += rev[i];
}

struct BPTree {
    Node* root;
    BPTree(): root(nullptr) {}

    LeafNode* find_leaf(const Record& key) {
        if (!root) return nullptr;
        Node* cur = root;
        while (!cur->is_leaf) {
            InternalNode* in = static_cast<InternalNode*>(cur);
            int child = 0;
            for (size_t i = 0; i < in->keys.size(); i++) {
                if (rec_cmp(in->keys[i], key) <= 0) child = (int)i + 1;
                else break;
            }
            cur = in->children[child];
        }
        return static_cast<LeafNode*>(cur);
    }

    void insert(const Record& key);
    void erase(const Record& key);
    void find(const char* qidx, uint8_t qlen, string& out);

    void save(const char* path);
    void load(const char* path);

private:
    Node* insert_rec(Node* cur, const Record& key, Record& sep_key, Node*& sep_child);
    bool erase_rec(Node* cur, const Record& key);
    void rebalance(InternalNode* parent, int ci);
    void assign_ids(Node* cur, uint32_t& next,
                    std::unordered_map<Node*, uint32_t>& idmap, vector<Node*>& ordered) {
        uint32_t id = next++;
        idmap[cur] = id;
        if (ordered.size() <= id) ordered.resize(id + 1);
        ordered[id] = cur;
        if (!cur->is_leaf) {
            InternalNode* in = static_cast<InternalNode*>(cur);
            for (Node* ch : in->children) assign_ids(ch, next, idmap, ordered);
        }
    }
};

Node* BPTree::insert_rec(Node* cur, const Record& key, Record& sep_key, Node*& sep_child) {
    if (cur->is_leaf) {
        LeafNode* leaf = static_cast<LeafNode*>(cur);
        int pos = 0;
        while (pos < (int)leaf->recs.size()) {
            int c = rec_cmp(leaf->recs[pos], key);
            if (c == 0) return nullptr;  // (index, value) already present: skip
            else if (c > 0) break;
            pos++;
        }
        leaf->recs.insert(leaf->recs.begin() + pos, key);
        if ((int)leaf->recs.size() > MAX_LEAF) {
            LeafNode* R = new LeafNode();
            int mid = (int)leaf->recs.size() / 2;
            for (int i = mid; i < (int)leaf->recs.size(); i++) R->recs.push_back(leaf->recs[i]);
            leaf->recs.resize(mid);
            R->next = leaf->next;
            leaf->next = R;
            sep_key = R->recs[0];
            sep_child = R;
            return R;
        }
        return nullptr;
    } else {
        InternalNode* in = static_cast<InternalNode*>(cur);
        int ci = 0;
        for (size_t i = 0; i < in->keys.size(); i++) {
            if (rec_cmp(in->keys[i], key) <= 0) ci = (int)i + 1;
            else break;
        }
        Record csep;
        Node* cchild;
        Node* res = insert_rec(in->children[ci], key, csep, cchild);
        if (res) {
            in->keys.insert(in->keys.begin() + ci, csep);
            in->children.insert(in->children.begin() + ci + 1, cchild);
            if ((int)in->keys.size() > MAX_INTERNAL) {
                InternalNode* R = new InternalNode();
                int mid = (int)in->keys.size() / 2;
                sep_key = in->keys[mid];
                for (int i = mid + 1; i < (int)in->keys.size(); i++) R->keys.push_back(in->keys[i]);
                for (int i = mid + 1; i < (int)in->children.size(); i++) R->children.push_back(in->children[i]);
                in->keys.resize(mid);
                in->children.resize(mid + 1);
                sep_child = R;
                return R;
            }
        }
        return nullptr;
    }
}

void BPTree::insert(const Record& key) {
    if (!root) root = new LeafNode();
    Record sep_key;
    Node* sep_child;
    Node* res = insert_rec(root, key, sep_key, sep_child);
    if (res) {
        InternalNode* nr = new InternalNode();
        nr->keys.push_back(sep_key);
        nr->children.push_back(root);
        nr->children.push_back(sep_child);
        root = nr;
    }
}

bool BPTree::erase_rec(Node* cur, const Record& key) {
    if (cur->is_leaf) {
        LeafNode* leaf = static_cast<LeafNode*>(cur);
        int pos = 0;
        while (pos < (int)leaf->recs.size()) {
            int c = rec_cmp(leaf->recs[pos], key);
            if (c == 0) { leaf->recs.erase(leaf->recs.begin() + pos); break; }
            else if (c > 0) break;
            pos++;
        }
        if (cur == root) return false;
        return (int)leaf->recs.size() < MIN_LEAF;
    } else {
        InternalNode* in = static_cast<InternalNode*>(cur);
        int ci = 0;
        for (size_t i = 0; i < in->keys.size(); i++) {
            if (rec_cmp(in->keys[i], key) <= 0) ci = (int)i + 1;
            else break;
        }
        bool under = erase_rec(in->children[ci], key);
        if (under) rebalance(in, ci);
        if (cur == root) return false;
        return (int)in->keys.size() < MIN_INTERNAL;
    }
}

void BPTree::erase(const Record& key) {
    if (!root) return;
    erase_rec(root, key);
    if (!root->is_leaf) {
        InternalNode* in = static_cast<InternalNode*>(root);
        if (in->keys.empty()) {
            root = in->children[0];
            delete in;
        }
    }
}

void BPTree::rebalance(InternalNode* p, int ci) {
    if (p->children[ci]->is_leaf) {
        LeafNode* L = static_cast<LeafNode*>(p->children[ci]);
        if (ci > 0) {
            LeafNode* LS = static_cast<LeafNode*>(p->children[ci - 1]);
            if ((int)LS->recs.size() > MIN_LEAF) {
                Record r = LS->recs.back();
                LS->recs.pop_back();
                L->recs.insert(L->recs.begin(), r);
                p->keys[ci - 1] = L->recs[0];
                return;
            }
        }
        if (ci < (int)p->children.size() - 1) {
            LeafNode* RS = static_cast<LeafNode*>(p->children[ci + 1]);
            if ((int)RS->recs.size() > MIN_LEAF) {
                Record r = RS->recs.front();
                RS->recs.erase(RS->recs.begin());
                L->recs.push_back(r);
                p->keys[ci] = RS->recs[0];
                return;
            }
        }
        if (ci > 0) {
            LeafNode* LS = static_cast<LeafNode*>(p->children[ci - 1]);
            for (auto& r : L->recs) LS->recs.push_back(r);
            LS->next = L->next;
            delete L;
            p->keys.erase(p->keys.begin() + ci - 1);
            p->children.erase(p->children.begin() + ci);
        } else {
            LeafNode* RS = static_cast<LeafNode*>(p->children[ci + 1]);
            for (auto& r : RS->recs) L->recs.push_back(r);
            L->next = RS->next;
            delete RS;
            p->keys.erase(p->keys.begin() + ci);
            p->children.erase(p->children.begin() + ci + 1);
        }
    } else {
        InternalNode* C = static_cast<InternalNode*>(p->children[ci]);
        if (ci > 0) {
            InternalNode* LS = static_cast<InternalNode*>(p->children[ci - 1]);
            if ((int)LS->keys.size() > MIN_INTERNAL) {
                Record old_sep = p->keys[ci - 1];
                C->keys.insert(C->keys.begin(), old_sep);
                Node* mc = LS->children.back();
                LS->children.pop_back();
                C->children.insert(C->children.begin(), mc);
                p->keys[ci - 1] = LS->keys.back();
                LS->keys.pop_back();
                return;
            }
        }
        if (ci < (int)p->children.size() - 1) {
            InternalNode* RS = static_cast<InternalNode*>(p->children[ci + 1]);
            if ((int)RS->keys.size() > MIN_INTERNAL) {
                Record old_sep = p->keys[ci];
                C->keys.push_back(old_sep);
                Node* mc = RS->children.front();
                RS->children.erase(RS->children.begin());
                C->children.push_back(mc);
                p->keys[ci] = RS->keys.front();
                RS->keys.erase(RS->keys.begin());
                return;
            }
        }
        if (ci > 0) {
            InternalNode* LS = static_cast<InternalNode*>(p->children[ci - 1]);
            LS->keys.push_back(p->keys[ci - 1]);
            for (auto& k : C->keys) LS->keys.push_back(k);
            for (auto ch : C->children) LS->children.push_back(ch);
            delete C;
            p->keys.erase(p->keys.begin() + ci - 1);
            p->children.erase(p->children.begin() + ci);
        } else {
            InternalNode* RS = static_cast<InternalNode*>(p->children[ci + 1]);
            C->keys.push_back(p->keys[ci]);
            for (auto& k : RS->keys) C->keys.push_back(k);
            for (auto ch : RS->children) C->children.push_back(ch);
            delete RS;
            p->keys.erase(p->keys.begin() + ci);
            p->children.erase(p->children.begin() + ci + 1);
        }
    }
}

void BPTree::find(const char* qidx, uint8_t qlen, string& out) {
    if (!root) { out += "null\n"; return; }
    Record key;
    memcpy(key.idx, qidx, qlen);
    key.ilen = qlen;
    key.value = INT32_MIN;
    LeafNode* leaf = find_leaf(key);
    int pos = 0;
    while (pos < (int)leaf->recs.size() && rec_cmp(leaf->recs[pos], key) < 0) pos++;
    bool any = false;
    LeafNode* cur = leaf;
    int p = pos;
    while (cur) {
        for (; p < (int)cur->recs.size(); p++) {
            Record& r = cur->recs[p];
            if (r.ilen == qlen && memcmp(r.idx, qidx, qlen) == 0) {
                if (any) out += ' ';
                append_int(out, r.value);
                any = true;
            } else {
                if (cmp_idx(r.idx, r.ilen, qidx, qlen) > 0) goto done;
            }
        }
        cur = cur->next;
        p = 0;
    }
done:
    if (!any) out += "null";
    out += '\n';
}

void BPTree::save(const char* path) {
    if (!root) {
        char hdr[PAGE_SIZE];
        memset(hdr, 0, PAGE_SIZE);
        uint32_t root_id = 0, pc = 1;
        memcpy(hdr, &root_id, 4);
        memcpy(hdr + 4, &pc, 4);
        string tmp = string(path) + ".tmp";
        FILE* f = fopen(tmp.c_str(), "wb");
        if (!f) return;
        fwrite(hdr, 1, PAGE_SIZE, f);
        fclose(f);
        rename(tmp.c_str(), path);
        return;
    }
    uint32_t next = 1;
    std::unordered_map<Node*, uint32_t> idmap;
    vector<Node*> ordered;
    assign_ids(root, next, idmap, ordered);
    uint32_t pc = next;
    string tmp = string(path) + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    char hdr[PAGE_SIZE];
    memset(hdr, 0, PAGE_SIZE);
    uint32_t root_id = idmap[root];
    memcpy(hdr, &root_id, 4);
    memcpy(hdr + 4, &pc, 4);
    fwrite(hdr, 1, PAGE_SIZE, f);
    for (uint32_t id = 1; id < pc; id++) {
        char buf[PAGE_SIZE];
        memset(buf, 0, PAGE_SIZE);
        Node* nd = ordered[id];
        if (nd->is_leaf) {
            LeafNode* lf = static_cast<LeafNode*>(nd);
            buf[0] = 1;
            uint16_t n = (uint16_t)lf->recs.size();
            memcpy(buf + 1, &n, 2);
            uint32_t nx = lf->next ? idmap[(Node*)lf->next] : 0;
            memcpy(buf + 3, &nx, 4);
            for (uint16_t i = 0; i < n; i++) pack_rec(buf + 8 + (uint32_t)i * 69, lf->recs[i]);
        } else {
            InternalNode* in = static_cast<InternalNode*>(nd);
            buf[0] = 0;
            uint16_t n = (uint16_t)in->keys.size();
            memcpy(buf + 1, &n, 2);
            for (uint16_t i = 0; i < n; i++) pack_rec(buf + 8 + (uint32_t)i * 69, in->keys[i]);
            for (uint32_t i = 0; i <= n; i++) {
                uint32_t c = idmap[in->children[i]];
                memcpy(buf + 8 + (uint32_t)n * 69 + i * 4, &c, 4);
            }
        }
        fseek(f, (long)(id * PAGE_SIZE), SEEK_SET);
        fwrite(buf, 1, PAGE_SIZE, f);
    }
    fclose(f);
    rename(tmp.c_str(), path);
}

void BPTree::load(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) { root = nullptr; return; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < PAGE_SIZE) { fclose(f); root = nullptr; return; }
    char hdr[PAGE_SIZE];
    if (fread(hdr, 1, PAGE_SIZE, f) != PAGE_SIZE) { fclose(f); root = nullptr; return; }
    uint32_t root_id, pc;
    memcpy(&root_id, hdr, 4);
    memcpy(&pc, hdr + 4, 4);
    if (root_id == 0 || pc < 2) { fclose(f); root = nullptr; return; }
    vector<Node*> nodes(pc, nullptr);
    vector<uint32_t> nextId(pc, 0);
    vector<vector<uint32_t>> childIds(pc);
    for (uint32_t id = 1; id < pc; id++) {
        char* b = new char[PAGE_SIZE];
        fseek(f, (long)(id * PAGE_SIZE), SEEK_SET);
        if (fread(b, 1, PAGE_SIZE, f) != PAGE_SIZE) { delete[] b; fclose(f); root = nullptr; return; }
        if (b[0] == 1) {
            LeafNode* lf = new LeafNode();
            uint16_t n;
            memcpy(&n, b + 1, 2);
            lf->recs.resize(n);
            for (uint16_t i = 0; i < n; i++) unpack_rec(b + 8 + (uint32_t)i * 69, lf->recs[i]);
            memcpy(&nextId[id], b + 3, 4);
            nodes[id] = lf;
        } else {
            InternalNode* in = new InternalNode();
            uint16_t n;
            memcpy(&n, b + 1, 2);
            in->keys.resize(n);
            in->children.resize(n + 1, nullptr);
            for (uint16_t i = 0; i < n; i++) {
                unpack_rec(b + 8 + (uint32_t)i * 69, in->keys[i]);
                uint32_t c;
                memcpy(&c, b + 8 + (uint32_t)n * 69 + i * 4, 4);
                childIds[id].push_back(c);
            }
            uint32_t c;
            memcpy(&c, b + 8 + (uint32_t)n * 69 + (uint32_t)n * 4, 4);
            childIds[id].push_back(c);
            nodes[id] = in;
        }
        delete[] b;
    }
    fclose(f);
    for (uint32_t id = 1; id < pc; id++) {
        if (!nodes[id]) continue;
        if (!nodes[id]->is_leaf) {
            InternalNode* in = static_cast<InternalNode*>(nodes[id]);
            for (size_t j = 0; j < childIds[id].size(); j++) in->children[j] = nodes[childIds[id][j]];
        } else {
            LeafNode* lf = static_cast<LeafNode*>(nodes[id]);
            lf->next = nextId[id] ? static_cast<LeafNode*>(nodes[nextId[id]]) : nullptr;
        }
    }
    root = nodes[root_id];
}

static char inbuf[1 << 20];
static size_t ipos = 0, ilen = 0;

static int next_token(char* out, int maxlen) {
    int c = -1;
    while (true) {
        if (ipos == ilen) {
            ilen = fread(inbuf, 1, sizeof(inbuf), stdin);
            ipos = 0;
            if (ilen == 0) return -1;
        }
        c = inbuf[ipos++];
        if (c != ' ' && c != '\n' && c != '\r' && c != '\t' && c != '\v' && c != '\f') break;
    }
    int len = 0;
    while (true) {
        if (len < maxlen - 1) out[len] = (char)c;
        len++;
        if (ipos == ilen) {
            ilen = fread(inbuf, 1, sizeof(inbuf), stdin);
            ipos = 0;
            if (ilen == 0) break;
        }
        c = inbuf[ipos++];
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\v' || c == '\f') {
            ipos--;
            break;
        }
    }
    out[len < maxlen - 1 ? len : maxlen - 1] = 0;
    return len;
}

int main() {
    BPTree tree;
    tree.load("bpt.dat");
    char tok[256];
    string out;
    out.reserve(1 << 20);
    long long n = 0;
    if (next_token(tok, 256) != -1) n = atoll(tok);
    for (long long i = 0; i < n; i++) {
        if (next_token(tok, 256) == -1) break;
        char cmd = tok[0];
        if (cmd == 'i') {
            if (next_token(tok, 256) == -1) break;
            uint8_t il = (uint8_t)strlen(tok);
            char valbuf[256];
            if (next_token(valbuf, 256) == -1) break;
            int val = atoi(valbuf);
            Record r;
            memcpy(r.idx, tok, il);
            r.ilen = il;
            r.value = val;
            tree.insert(r);
        } else if (cmd == 'd') {
            if (next_token(tok, 256) == -1) break;
            uint8_t il = (uint8_t)strlen(tok);
            char valbuf[256];
            if (next_token(valbuf, 256) == -1) break;
            int val = atoi(valbuf);
            Record r;
            memcpy(r.idx, tok, il);
            r.ilen = il;
            r.value = val;
            tree.erase(r);
        } else if (cmd == 'f') {
            if (next_token(tok, 256) == -1) break;
            uint8_t il = (uint8_t)strlen(tok);
            tree.find(tok, il, out);
        }
    }
    tree.save("bpt.dat");
    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
