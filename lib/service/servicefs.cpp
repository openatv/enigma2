#include <lib/base/eerror.h>
#include <lib/base/object.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <errno.h>
#include <limits.h>
#include <lib/service/servicefs.h>
#include <lib/service/service.h>
#include <lib/service/servicedvb.h>
#include <lib/base/init_num.h>
#include <lib/base/init.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace {

class MountTable
{
	enum { None, Direct, Indirect };
	std::map<std::string, int, std::less<>> m_mounts; // The last file system mounted on a path is the visible one.
	std::set<std::string, std::less<>> m_mfsymlinks; // Devices (major:minor)
	bool m_automounts = false;
	std::optional<std::chrono::steady_clock::time_point> m_time;

	static std::string unescape(const std::string &text)
	{
		std::string result;
		size_t i = 0;
		while (i < text.length())
		{
			bool escaped = text[i] == '\\' && i + 3 < text.length();
			result += escaped ? static_cast<char>(strtol(text.substr(i + 1, 3).c_str(), nullptr, 8)) : text[i];
			i += escaped ? 4 : 1;
		}
		return result;
	}

	void read()
	{
		m_mounts.clear();
		m_mfsymlinks.clear();
		m_automounts = false;
		std::ifstream file("/proc/self/mountinfo");
		std::string line;
		while (std::getline(file, line))
		{
			// id parent major:minor root mountpoint options [fields] - fstype source superoptions
			std::istringstream fields(line);
			std::string id, parent, device, root, mountpoint, field, fstype, source, options;
			fields >> id >> parent >> device >> root >> mountpoint;
			while (fields >> field && field != "-");
			fields >> fstype >> source >> options;
			options = "," + options + ",";
			int type = None;
			if (fstype == "autofs")
			{
				type = options.find(",indirect,") != std::string::npos ? Indirect : Direct;
				m_automounts = true;
			}
			else if (options.find(",mfsymlinks,") != std::string::npos)
				m_mfsymlinks.insert(device);
			m_mounts[unescape(mountpoint)] = type;
		}
	}

	bool isIdle(const std::string &path) const
	{
		auto it = m_mounts.find(path);
		if (it != m_mounts.end())
			return it->second == Direct;
		// Below the root of an indirect map every directory without a mount is a trigger.
		it = m_mounts.find(path.substr(0, path.rfind('/')));
		return it != m_mounts.end() && it->second == Indirect;
	}

public:
	static MountTable &current(bool refresh = false)
	{
		// Reused for a moment only, the table changes whenever the automounter mounts or expires something.
		static thread_local MountTable table;
		const auto now = std::chrono::steady_clock::now();
		if (refresh || !table.m_time || now - *table.m_time >= std::chrono::seconds(1))
		{
			table.read();
			table.m_time = now;
		}
		return table;
	}

	bool hasEmulatedLinks(dev_t device) const
	{
		return m_mfsymlinks.contains(std::to_string(major(device)) + ":" + std::to_string(minor(device)));
	}

	// Follows path one component at a time, so that nothing looks into an idle automount.
	bool leadsToIdleAutomount(const std::string &path) const
	{
		if (!m_automounts || path.empty() || path[0] != '/')
			return false;
		std::string done, rest = path;
		int links = 0;
		while (!rest.empty())
		{
			size_t start = rest.find_first_not_of('/');
			if (start == std::string::npos)
				break;
			size_t end = rest.find('/', start);
			std::string name = rest.substr(start, end == std::string::npos ? std::string::npos : end - start);
			rest = end == std::string::npos ? "" : rest.substr(end);
			if (name == ".")
				continue;
			if (name == "..")
			{
				done.erase(done.empty() ? 0 : done.rfind('/'));
				continue;
			}
			std::string next = done + "/" + name;
			if (isIdle(next))
				return true;
			std::array<char, PATH_MAX> target;
			ssize_t length = ::readlink(next.c_str(), target.data(), target.size());
			if (length <= 0)
			{
				done = next;
				continue;
			}
			if (++links > 40)
				return false;
			if (target[0] == '/')
				done.clear();
			rest = std::string(target.data(), length) + rest;
			if (target[0] != '/')
				rest = "/" + rest;
		}
		return false;
	}
};

}

class eStaticServiceFSInformation: public iStaticServiceInformation
{
	DECLARE_REF(eStaticServiceFSInformation);
public:
	RESULT getName(const eServiceReference &ref, std::string &name);
	int getLength(const eServiceReference &ref) { return -1; }
};

DEFINE_REF(eStaticServiceFSInformation);

RESULT eStaticServiceFSInformation::getName(const eServiceReference &ref, std::string &name)
{
	name = ref.path;
	return 0;
}

// eServiceFactoryFS

eServiceFactoryFS::eServiceFactoryFS()
{
	ePtr<eServiceCenter> sc;

	eServiceCenter::getPrivInstance(sc);
	if (sc)
	{
		std::list<std::string> extensions;
		sc->addServiceFactory(eServiceFactoryFS::id, this, extensions);
	}

	m_service_information = new eStaticServiceFSInformation();
}

eServiceFactoryFS::~eServiceFactoryFS()
{
	ePtr<eServiceCenter> sc;

	eServiceCenter::getPrivInstance(sc);
	if (sc)
		sc->removeServiceFactory(eServiceFactoryFS::id);
}

DEFINE_REF(eServiceFactoryFS)

	// iServiceHandler
RESULT eServiceFactoryFS::play(const eServiceReference &ref, ePtr<iPlayableService> &ptr)
{
	ptr = nullptr;
	return -1;
}

RESULT eServiceFactoryFS::record(const eServiceReference &ref, ePtr<iRecordableService> &ptr)
{
	ptr = nullptr;
	return -1;
}

RESULT eServiceFactoryFS::list(const eServiceReference &ref, ePtr<iListableService> &ptr)
{
	ptr = new eServiceFS(ref.path.c_str(), ref.getName().empty() ? (const char*)0 : ref.getName().c_str());
	return 0;
}

RESULT eServiceFactoryFS::info(const eServiceReference &ref, ePtr<iStaticServiceInformation> &ptr)
{
	ptr = m_service_information;
	return 0;
}

RESULT eServiceFactoryFS::offlineOperations(const eServiceReference &, ePtr<iServiceOfflineOperations> &ptr)
{
	ptr = nullptr;
	return -1;
}

bool eServiceFactoryFS::isIdleAutomount(const std::string &path)
{
	return MountTable::current().leadsToIdleAutomount(path);
}

// eServiceFS

DEFINE_REF(eServiceFS);

eServiceFS::eServiceFS(const char *path, const char *additional_extensions): path(path)
{
	m_list_valid = 0;
	if (additional_extensions)
	{
		size_t slen=strlen(additional_extensions);
		char buf[slen+1];
		char *tmp=0, *cmds = buf;
		memcpy(buf, additional_extensions, slen+1);

		// strip spaces at beginning
		while(cmds[0] == ' ')
		{
			++cmds;
			--slen;
		}

		// strip spaces at the end
		while(slen && cmds[slen-1] == ' ')
		{
			cmds[slen-1] = 0;
			--slen;
		}

		if (slen)
		{
			if (*cmds)
			{
				int id;
				char buf2[17]; /* additional extention string is 16 characters + null-termination */
				while(1)
				{
					tmp = strchr(cmds, ' ');
					if (tmp)
						*tmp = 0;
					if (strstr(cmds, "0x"))
					{
						if (sscanf(cmds, "0x%x:%16s", &id, buf2) == 2)
							m_additional_extensions[id].push_back(buf2);
						else
							eDebug("[eServiceFS] parse additional_extension (%s) failed", cmds);
					}
					else
					{
						if (sscanf(cmds, "%d:%16s", &id, buf2) == 2)
							m_additional_extensions[id].push_back(buf2);
						else
							eDebug("[eServiceFS] parse additional_extension (%s) failed", cmds);
					}
					if (!tmp)
						break;
					cmds = tmp+1;
					while (*cmds && *cmds == ' ')
						++cmds;
				}
			}
		}
	}
}

eServiceFS::~eServiceFS()
{
}

int lower(char c)
{
	return std::tolower(static_cast<unsigned char>(c));
}

int eServiceFS::getServiceTypeForFile(eServiceCenter *sc, const std::string &name)
{
	size_t e = name.rfind('.');
	if (e == std::string::npos || e + 1 >= name.length())
		return -1;
	std::string extension = name.substr(e + 1);
	std::transform(extension.begin(), extension.end(), extension.begin(), lower);
	int type = getServiceTypeForExtension(extension);
	return type != -1 ? type : sc->getServiceTypeForExtension(extension);
}

RESULT eServiceFS::getContent(std::list<eServiceReference> &list, bool sorted)
{
	DIR *d=opendir(path.c_str());
	if (!d)
		return -errno;

	// Opening the directory may have just mounted the share.
	const auto &mounts = MountTable::current(true);
	ePtr<eServiceCenter> sc;
	eServiceCenter::getPrivInstance(sc);

	// CIFS shares mounted with mfsymlinks report links as regular files.
	struct stat ds = {};
	const bool trustFiles = ::fstat(dirfd(d), &ds) == 0 && !mounts.hasEmulatedLinks(ds.st_dev);

	while (dirent *e=readdir(d))
	{
		if (!(strcmp(e->d_name, ".") && strcmp(e->d_name, "..")))
			continue;

		std::string filename = path + e->d_name;
		int type = getServiceTypeForFile(sc, e->d_name);
		bool isDirectory = e->d_type == DT_DIR;
		bool isLink = e->d_type == DT_LNK;

		// Resolve unreliable types without following a possible link into autofs.
		if (!isDirectory && !isLink && (e->d_type != DT_REG || !trustFiles))
		{
			struct stat s = {};
			if (::lstat(filename.c_str(), &s) < 0)
				continue;
			isDirectory = S_ISDIR(s.st_mode);
			isLink = S_ISLNK(s.st_mode);
		}
		const bool idleLink = isLink && mounts.leadsToIdleAutomount(filename);
		if (idleLink)
			isDirectory = type == -1;
		else if (isLink)
		{
			struct stat s = {};
			if (::stat(filename.c_str(), &s) < 0)
				continue;
			isDirectory = S_ISDIR(s.st_mode);
		}

		if (isDirectory)
		{
			filename += "/";
			eServiceReferenceFS service(eServiceFactoryFS::id,
				eServiceReferenceFS::isDirectory|
				eServiceReferenceFS::canDescent|eServiceReference::mustDescent|
				eServiceReferenceFS::shouldSort|eServiceReference::sort1,
				filename);
			service.data[0] = eServiceReferenceFS::directory;
			list.push_back(service);
		}
		else if (type != -1)
		{
			eServiceReferenceFS service(type,
				idleLink ? eServiceReference::isIdleFileLink : eServiceReference::noFlags,
				filename);
			service.data[0] = eServiceReferenceFS::file;
			list.push_back(service);
		}
	}
	closedir(d);

	if (sorted)
		list.sort(iListableServiceCompare(this));

	return 0;
}

//   The first argument of this function is a format string to specify the order and
//   the content of the returned list
//   useable format options are
//   R = Service Reference (as swig object .. this is very slow)
//   S = Service Reference (as python string object .. same as ref.toString())
//   C = Service Reference (as python string object .. same as ref.toCompareString())
//   N = Service Name (as python string object)
//   when exactly one return value per service is selected in the format string,
//   then each value is directly a list entry
//   when more than one value is returned per service, then the list is a list of
//   python tuples
//   unknown format string chars are returned as python None values !
PyObject *eServiceFS::getContent(const char* format, bool sorted)
{
	ePyObject ret;
	std::list<eServiceReference> tmplist;
	int retcount=1;

	if (!format || !(retcount=strlen(format)))
		format = "R"; // just return service reference swig object ...

	if (!getContent(tmplist, sorted))
	{
		int services=tmplist.size();
		ePtr<iStaticServiceInformation> sptr;
		eServiceCenterPtr service_center;

		if (strchr(format, 'N'))
			eServiceCenter::getPrivInstance(service_center);

		ret = PyList_New(services);
		std::list<eServiceReference>::iterator it(tmplist.begin());

		for (int cnt=0; cnt < services; ++cnt)
		{
			eServiceReference &ref=*it++;
			ePyObject tuple = retcount > 1 ? PyTuple_New(retcount) : ePyObject();
			for (int i=0; i < retcount; ++i)
			{
				ePyObject tmp;
				switch(format[i])
				{
				case 'R':  // service reference (swig)object
					tmp = NEW_eServiceReference(ref);
					break;
				case 'C':  // service reference compare string
					tmp = PyUnicode_FromString(ref.toCompareString().c_str());
					break;
				case 'S':  // service reference string
					tmp = PyUnicode_FromString(ref.toString().c_str());
					break;
				case 'N':  // service name
					if (service_center)
					{
						service_center->info(ref, sptr);
						if (sptr)
						{
							std::string name;
							sptr->getName(ref, name);
							if (name.length())
								tmp = PyUnicode_FromString(name.c_str());
						}
					}
					if (!tmp)
						tmp = PyUnicode_FromString("<n/a>");
					break;
				default:
					if (tuple)
					{
						tmp = Py_None;
						Py_INCREF(Py_None);
					}
					break;
				}
				if (tmp)
				{
					if (tuple)
						PyTuple_SET_ITEM(tuple, i, tmp);
					else
						PyList_SET_ITEM(ret, cnt, tmp);
				}
			}
			if (tuple)
				PyList_SET_ITEM(ret, cnt, tuple);
		}
	}
	return ret ? (PyObject*)ret : (PyObject*)PyList_New(0);
}

RESULT eServiceFS::getNext(eServiceReference &ptr)
{
	if (!m_list_valid)
	{
		m_list_valid = 1;
		int res = getContent(m_list);
		if (res)
			return res;
	}

	if (m_list.empty())
	{
		ptr = eServiceReference();
		return -ERANGE;
	}

	ptr = m_list.front();
	m_list.pop_front();
	return 0;
}

int eServiceFS::compareLessEqual(const eServiceReference &a, const eServiceReference &b)
{
		/* directories first */
	if ((a.flags & ~b.flags) & eServiceReference::isDirectory)
		return 1;
	else if ((~a.flags & b.flags) & eServiceReference::isDirectory)
		return 0;
		/* sort by filename */
	else
		return a.path < b.path;
}

RESULT eServiceFS::startEdit(ePtr<iMutableServiceList> &res)
{
	res = 0;
	return -1;
}

int eServiceFS::getServiceTypeForExtension(const char *str)
{
	for (std::map<int, std::list<std::string> >::iterator sit(m_additional_extensions.begin()); sit != m_additional_extensions.end(); ++sit)
	{
		for (std::list<std::string>::iterator eit(sit->second.begin()); eit != sit->second.end(); ++eit)
		{
			if (*eit == str)
				return sit->first;
		}
	}
	return -1;
}

int eServiceFS::getServiceTypeForExtension(const std::string &str)
{
	for (std::map<int, std::list<std::string> >::iterator sit(m_additional_extensions.begin()); sit != m_additional_extensions.end(); ++sit)
	{
		for (std::list<std::string>::iterator eit(sit->second.begin()); eit != sit->second.end(); ++eit)
		{
			if (*eit == str)
				return sit->first;
		}
	}
	return -1;
}

eAutoInitPtr<eServiceFactoryFS> init_eServiceFactoryFS(eAutoInitNumbers::service+1, "eServiceFactoryFS");
