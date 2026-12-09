#include "seed_table.h"

#include <sstream>

bool validProfileName(const std::string &name)
{
	if (name.empty() || name.size() > 24)
		return false;
	for (char c : name)
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
			return false;
	return true;
}

SeedTable SeedTable::parse(const std::string &text)
{
	SeedTable t;
	std::istringstream lines(text);
	std::string line;
	while (std::getline(lines, line)) {
		std::istringstream in(line);
		std::vector<std::string> f;
		for (std::string w; in >> w;)
			f.push_back(w);
		if (f.size() == 5) // before profiles: model and seed
			f.insert(f.begin() + 1, kDefaultProfile);
		if (f.size() != 6 || !validProfileName(f[1]))
			continue;
		Entry e{ f[0], f[1], {} };
		std::istringstream nums(f[2] + " " + f[3] + " " + f[4] + " " + f[5]);
		if (!(nums >> e.seed.exposureUs >> e.seed.gain >> e.seed.colourGains[0] >> e.seed.colourGains[1]) ||
		    !e.seed.valid() || t.find(e.model, e.profile) || t.entries_.size() >= kMaxSeeds)
			continue;
		t.entries_.push_back(e);
	}
	return t;
}

std::string SeedTable::format() const
{
	std::ostringstream o;
	for (const Entry &e : entries_)
		o << e.model << " " << e.profile << " " << e.seed.exposureUs << " " << e.seed.gain << " "
		  << e.seed.colourGains[0] << " " << e.seed.colourGains[1] << "\n";
	return o.str();
}

const Seed *SeedTable::find(const std::string &model, const std::string &profile) const
{
	for (const Entry &e : entries_)
		if (e.model == model && e.profile == profile)
			return &e.seed;
	return nullptr;
}

void SeedTable::put(const std::string &model, const std::string &profile, const Seed &seed)
{
	if (!seed.valid())
		return;
	for (auto it = entries_.begin(); it != entries_.end(); ++it)
		if (it->model == model && it->profile == profile) {
			entries_.erase(it);
			break;
		}
	entries_.insert(entries_.begin(), Entry{ model, profile, seed });
	if (entries_.size() > kMaxSeeds)
		entries_.resize(kMaxSeeds);
}
