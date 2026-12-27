#include "index/bplus_tree.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

using namespace std;

// 节点页的格式：
//   [0] 是否叶子  [4..8) 键的个数  [8..12) next  [16..) 内容
//   叶子：   个数 x (键 + RID)
//   内部节点：(个数+1) 个孩子页号，然后是 个数 个键
const int NODE_HEAD = 16;

int compareKey(const Key& a, const Key& b)
{
    for (int i = 0; i < a.n; i++) {
        if (a.v[i] < b.v[i]) return -1;
        if (a.v[i] > b.v[i]) return 1;
    }
    return 0;
}

BPlusTree::BPlusTree(const string& path)
{
    file = new PageFile(path);
    char buf[PAGE_SIZE];
    file->readPage(0, buf);
    memcpy(&root, buf, 4);
    memcpy(&keyCols, buf + 4, 4);
}

BPlusTree::~BPlusTree()
{
    delete file;
}

void BPlusTree::create(const string& path, int keyCols)
{
    vector<IndexEntry> empty;
    build(path, keyCols, empty);
}

int BPlusTree::leafMax()
{
    return (PAGE_SIZE - NODE_HEAD) / (keyCols * 8 + 8);
}

int BPlusTree::innerMax()
{
    return (PAGE_SIZE - NODE_HEAD - 4) / (keyCols * 8 + 4);
}

void BPlusTree::encodeNode(const Node& node, int keyCols, char* buf)
{
    memset(buf, 0, PAGE_SIZE);
    buf[0] = node.leaf ? 1 : 0;
    int count = node.keys.size();
    memcpy(buf + 4, &count, 4);
    memcpy(buf + 8, &node.next, 4);

    int pos = NODE_HEAD;
    if (node.leaf) {
        for (int i = 0; i < count; i++) {
            memcpy(buf + pos, node.keys[i].v, keyCols * 8);
            pos += keyCols * 8;
            memcpy(buf + pos, &node.rids[i].page, 4);
            memcpy(buf + pos + 4, &node.rids[i].slot, 4);
            pos += 8;
        }
    } else {
        for (int i = 0; i <= count; i++) {
            memcpy(buf + pos, &node.children[i], 4);
            pos += 4;
        }
        for (int i = 0; i < count; i++) {
            memcpy(buf + pos, node.keys[i].v, keyCols * 8);
            pos += keyCols * 8;
        }
    }
    if (pos > PAGE_SIZE) {
        throw runtime_error("index node overflow");
    }
}

BPlusTree::Node BPlusTree::readNode(int id)
{
    char buf[PAGE_SIZE];
    file->readPage(id, buf);

    Node node;
    node.leaf = (buf[0] == 1);
    int count;
    memcpy(&count, buf + 4, 4);
    memcpy(&node.next, buf + 8, 4);

    int pos = NODE_HEAD;
    Key k;
    k.n = keyCols;
    if (node.leaf) {
        node.keys.reserve(count);
        node.rids.reserve(count);
        for (int i = 0; i < count; i++) {
            memcpy(k.v, buf + pos, keyCols * 8);
            pos += keyCols * 8;
            RID r;
            memcpy(&r.page, buf + pos, 4);
            memcpy(&r.slot, buf + pos + 4, 4);
            pos += 8;
            node.keys.push_back(k);
            node.rids.push_back(r);
        }
    } else {
        node.children.resize(count + 1);
        for (int i = 0; i <= count; i++) {
            memcpy(&node.children[i], buf + pos, 4);
            pos += 4;
        }
        for (int i = 0; i < count; i++) {
            memcpy(k.v, buf + pos, keyCols * 8);
            pos += keyCols * 8;
            node.keys.push_back(k);
        }
    }
    return node;
}

void BPlusTree::writeNode(int id, const Node& node)
{
    char buf[PAGE_SIZE];
    encodeNode(node, keyCols, buf);
    file->writePage(id, buf);
}

int BPlusTree::newNode(const Node& node)
{
    char buf[PAGE_SIZE];
    encodeNode(node, keyCols, buf);
    return file->appendPage(buf);
}

void BPlusTree::writeHeader()
{
    char buf[PAGE_SIZE];
    memset(buf, 0, PAGE_SIZE);
    memcpy(buf, &root, 4);
    memcpy(buf + 4, &keyCols, 4);
    file->writePage(0, buf);
}

// 从根往下走到叶子。
// 查找时：键等于分隔键就往左走，这样能找到最左边那个可能有这个键的叶子；
// 插入时：键等于分隔键就往右走。
// path 记下经过的内部节点，插入分裂时要用。
int BPlusTree::findLeaf(const Key& key, bool forInsert, vector<int>* path, Node& leaf)
{
    int id = root;
    while (true) {
        leaf = readNode(id);
        if (leaf.leaf) {
            return id;
        }
        if (path != nullptr) {
            path->push_back(id);
        }

        int i = 0;
        int n = leaf.keys.size();
        if (forInsert) {
            while (i < n && compareKey(key, leaf.keys[i]) >= 0) i++;
        } else {
            while (i < n && compareKey(key, leaf.keys[i]) > 0) i++;
        }
        id = leaf.children[i];
    }
}

void BPlusTree::insert(const Key& key, RID rid)
{
    vector<int> path;
    Node leaf;
    int id = findLeaf(key, true, &path, leaf);

    // 放在所有相同键的后面
    int pos = 0;
    while (pos < (int)leaf.keys.size() && compareKey(leaf.keys[pos], key) <= 0) {
        pos++;
    }
    leaf.keys.insert(leaf.keys.begin() + pos, key);
    leaf.rids.insert(leaf.rids.begin() + pos, rid);

    if ((int)leaf.keys.size() <= leafMax()) {
        writeNode(id, leaf);
        return;
    }

    // 叶子满了，从中间劈成两半，右半边放到新页
    int mid = leaf.keys.size() / 2;
    Node right;
    right.leaf = true;
    right.keys.assign(leaf.keys.begin() + mid, leaf.keys.end());
    right.rids.assign(leaf.rids.begin() + mid, leaf.rids.end());
    leaf.keys.resize(mid);
    leaf.rids.resize(mid);

    right.next = leaf.next;
    int rightId = newNode(right);
    leaf.next = rightId;
    writeNode(id, leaf);

    // 右边叶子的第一个键作为分隔键交给父节点
    insertIntoParent(path, id, right.keys[0], rightId);
}

void BPlusTree::insertIntoParent(vector<int>& path, int left, const Key& sep, int right)
{
    if (path.empty()) {
        // 分裂的是根，长出一个新根，树高 +1
        Node r;
        r.leaf = false;
        r.keys.push_back(sep);
        r.children.push_back(left);
        r.children.push_back(right);
        root = newNode(r);
        writeHeader();
        return;
    }

    int pid = path.back();
    path.pop_back();
    Node p = readNode(pid);

    int i = 0;
    while (p.children[i] != left) {
        i++;
    }
    p.keys.insert(p.keys.begin() + i, sep);
    p.children.insert(p.children.begin() + i + 1, right);

    if ((int)p.keys.size() <= innerMax()) {
        writeNode(pid, p);
        return;
    }

    // 内部节点也满了：中间那个键提到上一层，左右各留一半
    int mid = p.keys.size() / 2;
    Key up = p.keys[mid];
    Node q;
    q.leaf = false;
    q.keys.assign(p.keys.begin() + mid + 1, p.keys.end());
    q.children.assign(p.children.begin() + mid + 1, p.children.end());
    p.keys.resize(mid);
    p.children.resize(mid + 1);

    int qid = newNode(q);
    writeNode(pid, p);
    insertIntoParent(path, pid, up, qid);
}

// 删除：只从叶子里拿掉这一项，不合并节点（叶子空了也留着）
bool BPlusTree::erase(const Key& key, RID rid)
{
    Node leaf;
    int id = findLeaf(key, false, nullptr, leaf);
    while (true) {
        for (int i = 0; i < (int)leaf.keys.size(); i++) {
            int c = compareKey(leaf.keys[i], key);
            if (c > 0) {
                return false;
            }
            if (c == 0 && sameRID(leaf.rids[i], rid)) {
                leaf.keys.erase(leaf.keys.begin() + i);
                leaf.rids.erase(leaf.rids.begin() + i);
                writeNode(id, leaf);
                return true;
            }
        }
        // 相同的键可能延续到右边的叶子
        if (leaf.next == -1) {
            return false;
        }
        id = leaf.next;
        leaf = readNode(id);
    }
}

vector<RID> BPlusTree::findEqual(const Key& key)
{
    vector<RID> result;
    Node leaf;
    findLeaf(key, false, nullptr, leaf);
    while (true) {
        for (int i = 0; i < (int)leaf.keys.size(); i++) {
            int c = compareKey(leaf.keys[i], key);
            if (c > 0) {
                return result;
            }
            if (c == 0) {
                result.push_back(leaf.rids[i]);
            }
        }
        if (leaf.next == -1) {
            return result;
        }
        leaf = readNode(leaf.next);
    }
}

vector<RID> BPlusTree::findRange(long long low, long long high)
{
    vector<RID> result;
    if (low > high) {
        return result;
    }

    Key k;
    k.n = 1;
    k.v[0] = low;
    Node leaf;
    findLeaf(k, false, nullptr, leaf);
    while (true) {
        for (int i = 0; i < (int)leaf.keys.size(); i++) {
            long long x = leaf.keys[i].v[0];
            if (x < low) {
                continue;
            }
            if (x > high) {
                return result;
            }
            result.push_back(leaf.rids[i]);
        }
        if (leaf.next == -1) {
            return result;
        }
        leaf = readNode(leaf.next);
    }
}

void BPlusTree::build(const string& path, int keyCols, vector<IndexEntry>& entries)
{
    sort(entries.begin(), entries.end(), [](const IndexEntry& a, const IndexEntry& b) {
        return compareKey(a.key, b.key) < 0;
    });

    PageFile::create(path);
    PageFile f(path);
    char buf[PAGE_SIZE];
    memset(buf, 0, PAGE_SIZE);
    f.appendPage(buf);   // 第 0 页先占位，最后再写文件头

    int leafCap = (PAGE_SIZE - NODE_HEAD) / (keyCols * 8 + 8);
    int innerCap = (PAGE_SIZE - NODE_HEAD - 4) / (keyCols * 8 + 4);

    // 当前这一层每个节点的页号，以及它管的第一个键
    vector<int> level;
    vector<Key> firstKey;

    // 1. 先把排好序的项依次装进叶子（叶子按顺序放在第 1、2、3... 页）
    int n = entries.size();
    int leafCount = (n + leafCap - 1) / leafCap;
    if (leafCount == 0) {
        leafCount = 1;   // 空表也要有一个空叶子当根
    }
    for (int j = 0; j < leafCount; j++) {
        Node leaf;
        leaf.leaf = true;
        int from = j * leafCap;
        int to = min(n, from + leafCap);
        for (int i = from; i < to; i++) {
            leaf.keys.push_back(entries[i].key);
            leaf.rids.push_back(entries[i].rid);
        }
        if (j + 1 < leafCount) {
            leaf.next = j + 2;
        }

        encodeNode(leaf, keyCols, buf);
        int id = f.appendPage(buf);
        level.push_back(id);
        if (!leaf.keys.empty()) {
            firstKey.push_back(leaf.keys[0]);
        } else {
            Key empty;
            empty.n = keyCols;
            firstKey.push_back(empty);
        }
    }

    // 2. 再一层一层往上建内部节点，直到只剩一个节点（根）
    while (level.size() > 1) {
        vector<int> upper;
        vector<Key> upperFirst;
        for (int a = 0; a < (int)level.size(); a += innerCap + 1) {
            int b = min((int)level.size(), a + innerCap + 1);
            Node inner;
            inner.leaf = false;
            for (int i = a; i < b; i++) {
                inner.children.push_back(level[i]);
                if (i > a) {
                    inner.keys.push_back(firstKey[i]);
                }
            }
            encodeNode(inner, keyCols, buf);
            upper.push_back(f.appendPage(buf));
            upperFirst.push_back(firstKey[a]);
        }
        level = upper;
        firstKey = upperFirst;
    }

    // 3. 写文件头
    int root = level[0];
    memset(buf, 0, PAGE_SIZE);
    memcpy(buf, &root, 4);
    memcpy(buf + 4, &keyCols, 4);
    f.writePage(0, buf);
}
