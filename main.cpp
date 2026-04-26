// Problem 016 - File Storage BPT (B+ Tree on file)
// Implementation of a key-value store using B+ Tree with file persistence.
// Composite key = (index_string, value_int).
// Operations: insert / delete / find (returns all values for index, ascending).

#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <climits>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>

static const int IDX_LEN = 65;          // 64 chars + null terminator
static const int M = 100;               // max keys per node
static const int MIN_KEYS = M / 2;      // min keys for non-root nodes
static const char* DATA_FILE = "bpt.dat";

#pragma pack(push, 1)
struct Pair {
    char idx[IDX_LEN];
    int  val;
};
#pragma pack(pop)

// Node layout: leaf or internal.
// For leaf  : keys[0..n-1] are the n entries; next = offset of next leaf.
// For inter : keys[0..n-1] are separators; children[0..n] are child offsets.
struct Node {
    int  is_leaf;
    int  n;
    int  next;
    int  pad;
    Pair keys[M + 1];
    int  children[M + 2];
};

static const int NODE_SIZE = sizeof(Node);

struct Header {
    int root;       // root offset (-1 if empty)
    int total;      // total blocks ever allocated (for offset calc)
    int free_head;  // free list head (-1 if none)
    int pad;
};

static const int HEADER_SIZE = sizeof(Header);

static inline int pcmp(const Pair& a, const Pair& b) {
    int c = std::strcmp(a.idx, b.idx);
    if (c != 0) return c;
    if (a.val < b.val) return -1;
    if (a.val > b.val) return 1;
    return 0;
}

class BPT {
    int fd;
    Header h;

public:
    BPT() {
        struct stat st;
        bool exists = (stat(DATA_FILE, &st) == 0 && st.st_size >= (off_t)HEADER_SIZE);
        fd = ::open(DATA_FILE, O_RDWR | O_CREAT, 0644);
        if (fd < 0) { perror("open"); std::exit(1); }
        if (!exists) {
            h.root = -1;
            h.total = 0;
            h.free_head = -1;
            h.pad = 0;
            ::pwrite(fd, &h, HEADER_SIZE, 0);
        } else {
            ::pread(fd, &h, HEADER_SIZE, 0);
        }
    }
    ~BPT() {
        ::pwrite(fd, &h, HEADER_SIZE, 0);
        ::close(fd);
    }

    int alloc_block() {
        if (h.free_head != -1) {
            int off = h.free_head;
            int next;
            ::pread(fd, &next, sizeof(int), off);
            h.free_head = next;
            return off;
        }
        int off = HEADER_SIZE + h.total * NODE_SIZE;
        h.total++;
        return off;
    }

    void free_block(int off) {
        ::pwrite(fd, &h.free_head, sizeof(int), off);
        h.free_head = off;
    }

    void read_node(int off, Node& nd) {
        ::pread(fd, &nd, NODE_SIZE, off);
    }
    void write_node(int off, const Node& nd) {
        ::pwrite(fd, &nd, NODE_SIZE, off);
    }

    void insert(const Pair& p) {
        if (h.root == -1) {
            Node leaf;
            std::memset(&leaf, 0, sizeof(Node));
            leaf.is_leaf = 1;
            leaf.n = 1;
            leaf.next = -1;
            leaf.keys[0] = p;
            int off = alloc_block();
            write_node(off, leaf);
            h.root = off;
            return;
        }
        int new_off = -1;
        Pair new_key{};
        bool split = insert_rec(h.root, p, new_off, new_key);
        if (split) {
            Node root;
            std::memset(&root, 0, sizeof(Node));
            root.is_leaf = 0;
            root.n = 1;
            root.next = -1;
            root.keys[0] = new_key;
            root.children[0] = h.root;
            root.children[1] = new_off;
            int new_root_off = alloc_block();
            write_node(new_root_off, root);
            h.root = new_root_off;
        }
    }

    // returns true if split, fills new_off + new_key
    bool insert_rec(int off, const Pair& p, int& new_off, Pair& new_key) {
        Node nd;
        read_node(off, nd);
        if (nd.is_leaf) {
            int lo = 0, hi = nd.n;
            while (lo < hi) {
                int mid = (lo + hi) >> 1;
                if (pcmp(nd.keys[mid], p) < 0) lo = mid + 1; else hi = mid;
            }
            if (lo < nd.n && pcmp(nd.keys[lo], p) == 0) return false; // duplicate -> ignore
            for (int i = nd.n; i > lo; --i) nd.keys[i] = nd.keys[i - 1];
            nd.keys[lo] = p;
            nd.n++;
            if (nd.n <= M) {
                write_node(off, nd);
                return false;
            }
            // split leaf
            Node sib;
            std::memset(&sib, 0, sizeof(Node));
            sib.is_leaf = 1;
            int half = (M + 1) / 2;
            sib.n = nd.n - half;
            for (int i = 0; i < sib.n; ++i) sib.keys[i] = nd.keys[half + i];
            nd.n = half;
            sib.next = nd.next;
            int sib_off = alloc_block();
            nd.next = sib_off;
            write_node(off, nd);
            write_node(sib_off, sib);
            new_off = sib_off;
            new_key = sib.keys[0];
            return true;
        } else {
            int lo = 0, hi = nd.n;
            while (lo < hi) {
                int mid = (lo + hi) >> 1;
                if (pcmp(nd.keys[mid], p) <= 0) lo = mid + 1; else hi = mid;
            }
            int child_idx = lo;
            int child_off = nd.children[child_idx];
            int sub_new_off = -1;
            Pair sub_new_key{};
            bool sub_split = insert_rec(child_off, p, sub_new_off, sub_new_key);
            if (!sub_split) return false;

            for (int i = nd.n; i > child_idx; --i) {
                nd.keys[i] = nd.keys[i - 1];
                nd.children[i + 1] = nd.children[i];
            }
            nd.keys[child_idx] = sub_new_key;
            nd.children[child_idx + 1] = sub_new_off;
            nd.n++;
            if (nd.n <= M) {
                write_node(off, nd);
                return false;
            }
            // split internal
            Node sib;
            std::memset(&sib, 0, sizeof(Node));
            sib.is_leaf = 0;
            int half = nd.n / 2;
            new_key = nd.keys[half];
            sib.n = nd.n - half - 1;
            for (int i = 0; i < sib.n; ++i) sib.keys[i] = nd.keys[half + 1 + i];
            for (int i = 0; i <= sib.n; ++i) sib.children[i] = nd.children[half + 1 + i];
            nd.n = half;
            int sib_off = alloc_block();
            write_node(off, nd);
            write_node(sib_off, sib);
            new_off = sib_off;
            return true;
        }
    }

    void remove(const Pair& p) {
        if (h.root == -1) return;
        bool too_small = false;
        bool removed = remove_rec(h.root, p, too_small);
        if (!removed) return;
        Node root_nd;
        read_node(h.root, root_nd);
        if (!root_nd.is_leaf && root_nd.n == 0) {
            int new_root = root_nd.children[0];
            free_block(h.root);
            h.root = new_root;
        } else if (root_nd.is_leaf && root_nd.n == 0) {
            free_block(h.root);
            h.root = -1;
        }
    }

    bool remove_rec(int off, const Pair& p, bool& too_small) {
        Node nd;
        read_node(off, nd);
        if (nd.is_leaf) {
            int lo = 0, hi = nd.n;
            while (lo < hi) {
                int mid = (lo + hi) >> 1;
                if (pcmp(nd.keys[mid], p) < 0) lo = mid + 1; else hi = mid;
            }
            if (lo >= nd.n || pcmp(nd.keys[lo], p) != 0) {
                too_small = false;
                return false;
            }
            for (int i = lo; i < nd.n - 1; ++i) nd.keys[i] = nd.keys[i + 1];
            nd.n--;
            write_node(off, nd);
            too_small = (nd.n < MIN_KEYS);
            return true;
        }
        int lo = 0, hi = nd.n;
        while (lo < hi) {
            int mid = (lo + hi) >> 1;
            if (pcmp(nd.keys[mid], p) <= 0) lo = mid + 1; else hi = mid;
        }
        int child_idx = lo;
        int child_off = nd.children[child_idx];
        bool child_too_small = false;
        bool removed = remove_rec(child_off, p, child_too_small);
        if (!removed) {
            too_small = false;
            return false;
        }
        if (!child_too_small) {
            too_small = false;
            return true;
        }
        Node child_nd;
        read_node(child_off, child_nd);

        // try borrow from left
        if (child_idx > 0) {
            Node left;
            int left_off = nd.children[child_idx - 1];
            read_node(left_off, left);
            if (left.n > MIN_KEYS) {
                if (child_nd.is_leaf) {
                    for (int i = child_nd.n; i > 0; --i) child_nd.keys[i] = child_nd.keys[i - 1];
                    child_nd.keys[0] = left.keys[left.n - 1];
                    child_nd.n++;
                    left.n--;
                    nd.keys[child_idx - 1] = child_nd.keys[0];
                } else {
                    for (int i = child_nd.n; i > 0; --i) child_nd.keys[i] = child_nd.keys[i - 1];
                    for (int i = child_nd.n + 1; i > 0; --i) child_nd.children[i] = child_nd.children[i - 1];
                    child_nd.keys[0] = nd.keys[child_idx - 1];
                    child_nd.children[0] = left.children[left.n];
                    child_nd.n++;
                    nd.keys[child_idx - 1] = left.keys[left.n - 1];
                    left.n--;
                }
                write_node(off, nd);
                write_node(left_off, left);
                write_node(child_off, child_nd);
                too_small = false;
                return true;
            }
        }
        // try borrow from right
        if (child_idx < nd.n) {
            Node right;
            int right_off = nd.children[child_idx + 1];
            read_node(right_off, right);
            if (right.n > MIN_KEYS) {
                if (child_nd.is_leaf) {
                    child_nd.keys[child_nd.n] = right.keys[0];
                    child_nd.n++;
                    for (int i = 0; i < right.n - 1; ++i) right.keys[i] = right.keys[i + 1];
                    right.n--;
                    nd.keys[child_idx] = right.keys[0];
                } else {
                    child_nd.keys[child_nd.n] = nd.keys[child_idx];
                    child_nd.children[child_nd.n + 1] = right.children[0];
                    child_nd.n++;
                    nd.keys[child_idx] = right.keys[0];
                    for (int i = 0; i < right.n - 1; ++i) right.keys[i] = right.keys[i + 1];
                    for (int i = 0; i < right.n; ++i) right.children[i] = right.children[i + 1];
                    right.n--;
                }
                write_node(off, nd);
                write_node(right_off, right);
                write_node(child_off, child_nd);
                too_small = false;
                return true;
            }
        }
        // merge
        if (child_idx > 0) {
            // merge child into left
            Node left;
            int left_off = nd.children[child_idx - 1];
            read_node(left_off, left);
            if (left.is_leaf) {
                for (int i = 0; i < child_nd.n; ++i) left.keys[left.n + i] = child_nd.keys[i];
                left.n += child_nd.n;
                left.next = child_nd.next;
            } else {
                left.keys[left.n] = nd.keys[child_idx - 1];
                for (int i = 0; i < child_nd.n; ++i) left.keys[left.n + 1 + i] = child_nd.keys[i];
                for (int i = 0; i <= child_nd.n; ++i) left.children[left.n + 1 + i] = child_nd.children[i];
                left.n = left.n + 1 + child_nd.n;
            }
            for (int i = child_idx - 1; i < nd.n - 1; ++i) {
                nd.keys[i] = nd.keys[i + 1];
                nd.children[i + 1] = nd.children[i + 2];
            }
            nd.n--;
            free_block(child_off);
            write_node(left_off, left);
            write_node(off, nd);
        } else {
            // merge right into child
            Node right;
            int right_off = nd.children[child_idx + 1];
            read_node(right_off, right);
            if (child_nd.is_leaf) {
                for (int i = 0; i < right.n; ++i) child_nd.keys[child_nd.n + i] = right.keys[i];
                child_nd.n += right.n;
                child_nd.next = right.next;
            } else {
                child_nd.keys[child_nd.n] = nd.keys[child_idx];
                for (int i = 0; i < right.n; ++i) child_nd.keys[child_nd.n + 1 + i] = right.keys[i];
                for (int i = 0; i <= right.n; ++i) child_nd.children[child_nd.n + 1 + i] = right.children[i];
                child_nd.n = child_nd.n + 1 + right.n;
            }
            for (int i = child_idx; i < nd.n - 1; ++i) {
                nd.keys[i] = nd.keys[i + 1];
                nd.children[i + 1] = nd.children[i + 2];
            }
            nd.n--;
            free_block(right_off);
            write_node(child_off, child_nd);
            write_node(off, nd);
        }
        too_small = (nd.n < MIN_KEYS);
        return true;
    }

    void find(const char* idx, std::string& out) {
        out.clear();
        if (h.root == -1) {
            out = "null";
            return;
        }
        Pair lo;
        std::memset(&lo, 0, sizeof(Pair));
        std::strncpy(lo.idx, idx, IDX_LEN - 1);
        lo.val = INT_MIN;

        int cur = h.root;
        Node nd;
        while (true) {
            read_node(cur, nd);
            if (nd.is_leaf) break;
            int l = 0, r = nd.n;
            while (l < r) {
                int mid = (l + r) >> 1;
                if (pcmp(nd.keys[mid], lo) <= 0) l = mid + 1; else r = mid;
            }
            cur = nd.children[l];
        }
        // first index in this leaf where keys[i].idx >= idx
        int l = 0, r = nd.n;
        while (l < r) {
            int mid = (l + r) >> 1;
            if (std::strcmp(nd.keys[mid].idx, idx) < 0) l = mid + 1; else r = mid;
        }
        bool first = true;
        char buf[16];
        int i = l;
        while (true) {
            while (i < nd.n) {
                if (std::strcmp(nd.keys[i].idx, idx) != 0) {
                    if (first) out = "null";
                    return;
                }
                if (!first) out.push_back(' ');
                first = false;
                int n = std::snprintf(buf, sizeof(buf), "%d", nd.keys[i].val);
                out.append(buf, n);
                ++i;
            }
            if (nd.next == -1) break;
            read_node(nd.next, nd);
            i = 0;
        }
        if (first) out = "null";
    }
};

int main() {
    BPT bpt;
    int n;
    if (std::scanf("%d", &n) != 1) return 0;

    char op[16];
    Pair p;
    std::string out;
    out.reserve(1 << 16);
    std::string final_out;
    final_out.reserve(1 << 20);

    for (int i = 0; i < n; ++i) {
        if (std::scanf("%15s", op) != 1) break;
        if (op[0] == 'i') {
            std::memset(&p, 0, sizeof(Pair));
            std::scanf("%64s %d", p.idx, &p.val);
            bpt.insert(p);
        } else if (op[0] == 'd') {
            std::memset(&p, 0, sizeof(Pair));
            std::scanf("%64s %d", p.idx, &p.val);
            bpt.remove(p);
        } else { // find
            char idx[IDX_LEN];
            std::memset(idx, 0, sizeof(idx));
            std::scanf("%64s", idx);
            bpt.find(idx, out);
            final_out.append(out);
            final_out.push_back('\n');
        }
    }
    std::fwrite(final_out.data(), 1, final_out.size(), stdout);
    return 0;
}
