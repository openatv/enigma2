#include <sys/time.h>
#include <sys/resource.h>
#include <lib/base/console.h>
#include <lib/base/eerror.h>
#include <lib/base/ioprio.h>
#include <sys/vfs.h> // for statfs
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <vector>

#include <string.h>
#include <string>

int bidirpipe(int pfd[], const char *cmd , const char * const argv[], const char *cwd)
{
	int pfdin[2];  /* from child to parent */
	int pfdout[2]; /* from parent to child */
	int pfderr[2]; /* stderr from child to parent */
	int pid;       /* child's pid */

	/* The output of commands is parsed and has to be in English. Only LC_CTYPE needs a locale file. Must be done before vfork. */
	std::string lang = "LANG=C";
	std::string ctype = "LC_CTYPE=C.UTF-8";
	std::vector<char*> env;
	for (char** e = environ; e && *e; ++e) {
		if (strncmp(*e, "LC_", 3) && strncmp(*e, "LANGUAGE=", 9) && strncmp(*e, "LANG=", 5))
			env.push_back(*e);
	}
	env.push_back(lang.data());
	env.push_back(ctype.data());
	env.push_back(nullptr);

	if ( pipe(pfdin) == -1 || pipe(pfdout) == -1 || pipe(pfderr) == -1)
		return(-1);

	if ( ( pid = vfork() ) == -1 )
		return(-1);
	else if (pid == 0) /* child process */
	{
		setsid();
		/* enigma2 runs in the background of enigma2.sh, which ignores these;
		 * an ignored signal stays ignored across exec and sendCtrlC would not
		 * reach the child */
		signal(SIGINT, SIG_DFL);
		signal(SIGQUIT, SIG_DFL);
		if ( close(0) == -1 || close(1) == -1 || close(2) == -1 )
			_exit(0);

		if (dup(pfdout[0]) != 0 || dup(pfdin[1]) != 1 || dup(pfderr[1]) != 2 )
			_exit(0);

		if (close(pfdout[0]) == -1 || close(pfdout[1]) == -1 ||
				close(pfdin[0]) == -1 || close(pfdin[1]) == -1 ||
				close(pfderr[0]) == -1 || close(pfderr[1]) == -1 )
			_exit(0);

		for (unsigned int i=3; i < 90; ++i )
			close(i);

		if (cwd && chdir(cwd) < 0)
			eDebug("[eConsoleAppContainer] failed to change directory to %s (%m)", cwd);

		execvpe(cmd, (char* const*)argv, env.data());
		/* the vfork will actually suspend the parent thread until execvpe is called. thus it's ok to use the shared arg/cmdline pointers here. */
		eDebug("[eConsoleAppContainer] Finished %s", cmd);
		_exit(0);
	}
	if (close(pfdout[0]) == -1 || close(pfdin[1]) == -1 || close(pfderr[1]) == -1)
		return(-1);

	pfd[0] = pfdin[0];
	pfd[1] = pfdout[1];
	pfd[2] = pfderr[0];

	return(pid);
}

DEFINE_REF(eConsoleAppContainer);

eConsoleAppContainer::eConsoleAppContainer():
	pid(-1),
	killstate(0),
	buffer(2048)
{
	for (int i=0; i < 3; ++i)
	{
		fd[i]=-1;
		filefd[i]=-1;
	}
}

int eConsoleAppContainer::setCWD( const char *path )
{
	struct stat dir_stat = {};

	if (stat(path, &dir_stat) == -1)
		return -1;

	if (!S_ISDIR(dir_stat.st_mode))
		return -2;

	m_cwd = path;
	return 0;
}

void eConsoleAppContainer::setBufferSize(int size)
{
	if (size > 0)
		buffer.resize(size);
}

int eConsoleAppContainer::execute( const char *cmd )
{
	// setLineMode is intentionally not applied to the shell form: stdbuf
	// wrapping /bin/sh only affects the shell's own buffering, not the
	// child process it spawns via -c.
	const char *argv[] = { "/bin/sh", "-c", cmd, nullptr };
	return startProcess(argv[0], argv);
}

int eConsoleAppContainer::execute(const char *cmdline, const char * const argv[])
{
	if (m_line_mode && access("/usr/bin/stdbuf", X_OK) == 0)
	{
		std::vector<const char *> wrapped;
		wrapped.push_back("/usr/bin/stdbuf");
		wrapped.push_back("-oL");
		wrapped.push_back("-eL");
		wrapped.push_back(cmdline);
		for (int i = 1; argv[i]; ++i)
			wrapped.push_back(argv[i]);
		wrapped.push_back(nullptr);
		return startProcess("/usr/bin/stdbuf", (const char * const *)wrapped.data());
	}
	return startProcess(cmdline, argv);
}

int eConsoleAppContainer::startProcess(const char *cmdline, const char * const argv[])
{
	if (running())
		return -1;

	eDebug("[eConsoleAppContainer] Starting %s", cmdline);
	pid=-1;
	killstate=0;

	// get one read, one write and the err pipe to the prog..
	pid = bidirpipe(fd, cmdline, argv, m_cwd.empty() ? 0 : m_cwd.c_str());

	if ( pid == -1 ) {
		eDebug("[eConsoleAppContainer] failed to start %s", cmdline);
		return -3;
	}


	if( m_nice != -1) {
		eDebug("[eConsoleAppContainer] use priority %d" , m_nice);
		if (setpriority(PRIO_PROCESS, pid, m_nice) < 0 )
			eDebug("[eConsoleAppContainer] failed to set priority to %d" , m_nice);
	}

	if(m_ionice != -1) {
		if( m_ionice == 8) {
			eDebug("[eConsoleAppContainer] use IOPRIO_CLASS_IDLE");
			setIoPrio(IOPRIO_CLASS_IDLE, 7, pid);
		}
		else {
			eDebug("[eConsoleAppContainer] use IOPRIO_CLASS_BE / %d", m_ionice);
			setIoPrio(IOPRIO_CLASS_BE, m_ionice, pid);
		}
	}

//	eDebug("[eConsoleAppContainer] pipe in = %d, out = %d, err = %d", fd[0], fd[1], fd[2]);

	::fcntl(fd[0], F_SETFL, O_NONBLOCK);
	::fcntl(fd[1], F_SETFL, O_NONBLOCK);
	::fcntl(fd[2], F_SETFL, O_NONBLOCK);
	in = eSocketNotifier::create(eApp, fd[0], eSocketNotifier::Read|eSocketNotifier::Priority|eSocketNotifier::Hungup );
	out = eSocketNotifier::create(eApp, fd[1], eSocketNotifier::Write, false);
	err = eSocketNotifier::create(eApp, fd[2], eSocketNotifier::Read|eSocketNotifier::Priority );
	CONNECT(in->activated, eConsoleAppContainer::readyRead);
	CONNECT(out->activated, eConsoleAppContainer::readyWrite);
	CONNECT(err->activated, eConsoleAppContainer::readyErrRead);
	in->m_clients.push_back(this);
	out->m_clients.push_back(this);
	err->m_clients.push_back(this);

	return 0;
}

eConsoleAppContainer::~eConsoleAppContainer()
{
	kill();
}

void eConsoleAppContainer::kill()
{
	if ( killstate != -1 && pid != -1 )
	{
		eDebug("[eConsoleAppContainer] user kill(SIGKILL)");
		killstate=-1;
		/*
		 * Use a negative pid value, to signal the whole process group
		 * ('pid' might not even be running anymore at this point)
		 */
		::kill(-pid, SIGKILL);
		closePipes();
	}
	while( !outbuf.empty() ) // cleanup out buffer
	{
		queue_data d = outbuf.front();
		outbuf.pop();
		delete [] d.data;
	}
	in = 0;
	out = 0;
	err = 0;

	for (int i=0; i < 3; ++i)
	{
		if ( filefd[i] >= 0 )
			close(filefd[i]);
	}
}

void eConsoleAppContainer::sendCtrlC()
{
	if ( killstate != -1 && pid != -1 )
	{
		eDebug("[eConsoleAppContainer] user send SIGINT(Ctrl-C)");
		/*
		 * Use a negative pid value, to signal the whole process group
		 * ('pid' might not even be running anymore at this point)
		 */
		::kill(-pid, SIGINT);
	}
}

void eConsoleAppContainer::sendEOF()
{
	if (out)
		out->stop();
	if (fd[1] != -1)
	{
		::close(fd[1]);
		fd[1]=-1;
	}
}

void eConsoleAppContainer::closePipes()
{
	if (in)
		in->stop();
	if (out)
		out->stop();
	if (err)
		err->stop();
	if (fd[0] != -1)
	{
		::close(fd[0]);
		fd[0]=-1;
	}
	if (fd[1] != -1)
	{
		::close(fd[1]);
		fd[1]=-1;
	}
	if (fd[2] != -1)
	{
		::close(fd[2]);
		fd[2]=-1;
	}
	while( outbuf.size() ) // cleanup out buffer
	{
		queue_data d = outbuf.front();
		outbuf.pop();
		delete [] d.data;
	}
	in = 0; out = 0; err = 0;
	pid = -1;
}

void eConsoleAppContainer::readyRead(int what)
{
	bool hungup = what & eSocketNotifier::Hungup;
	if (what & (eSocketNotifier::Priority|eSocketNotifier::Read))
	{
//		eDebug("[eConsoleAppContainer] readyRead what = %d", what);
		char* buf = &buffer[0];
		int rd;
		while((rd = read(fd[0], buf, buffer.size()-1)) > 0)
		{
			buf[rd]=0;
			/*emit*/ dataAvail(std::make_pair(buf, rd));
			stdoutAvail(std::make_pair(buf, rd));
			if ( filefd[1] >= 0 )
			{
				ssize_t ret = ::write(filefd[1], buf, rd);
				if (ret < 0) eDebug("[eConsoleAppContainer] write failed: %m");
			}
			if (!hungup)
				break;
		}
	}
	readyErrRead(eSocketNotifier::Priority|eSocketNotifier::Read); /* be sure to flush all data which might be already written */
	if (hungup)
	{
		int childstatus;
		int retval = killstate;
		/*
		 * We have to call 'wait' on the child process, in order to avoid zombies.
		 * Also, this gives us the chance to provide better exit status info to appClosed.
		 */
		if (::waitpid(-pid, &childstatus, 0) > 0)
		{
			if (WIFEXITED(childstatus))
			{
				retval = WEXITSTATUS(childstatus);
			}
		}
		closePipes();
		/*emit*/ appClosed(retval);
	}
}

int eConsoleAppContainer::waitPID()
{
	int status;
	int w;
	// wait for process end
	do {
		w = waitpid(pid, &status, 0);
		if (w == -1) {
			eDebug("[eConsoleAppContainer] waitPID pid = %d error %d.", pid, w);
			return w;
		}
		if (WIFEXITED(status)) {
			eTrace("[eConsoleAppContainer] pid = %d exited with status %d.", pid, WEXITSTATUS(status));
		} else if (WIFSIGNALED(status)) {
			eDebug("[eConsoleAppContainer] pid = %d killed by signal %d.", pid, WTERMSIG(status));
		} else if (WIFSTOPPED(status)) {
			eDebug("[eConsoleAppContainer] pid = %d stopped by signal %d.", pid, WSTOPSIG(status));
		} else if (WIFCONTINUED(status)) {
			eDebug("[eConsoleAppContainer] pid = %d continued.", pid);
		}
	} while (!WIFEXITED(status) && !WIFSIGNALED(status));

	// force hungup
	readyRead(eSocketNotifier::Hungup);
	return 0;
}

void eConsoleAppContainer::readyErrRead(int what)
{
	if (what & (eSocketNotifier::Priority|eSocketNotifier::Read))
	{
//		eDebug("[eConsoleAppContainer] readyErrRead what = %d", what);
		char* buf = &buffer[0];
		int rd;
		while((rd = read(fd[2], buf, buffer.size()-1)) > 0)
		{
/*			for ( int i = 0; i < rd; i++ )
				eDebug("[eConsoleAppContainer] %d = %c (%02x)", i, buf[i], buf[i] );*/
			buf[rd]=0;
			/*emit*/ dataAvail(std::make_pair(buf, rd));
			stderrAvail(std::make_pair(buf, rd));
		}
	}
}

void eConsoleAppContainer::write( const char *data, int len )
{
	char *tmp = new char[len];
	memcpy(tmp, data, len);
	outbuf.push(queue_data(tmp,len));
	if (out)
		out->start();
}

void eConsoleAppContainer::readyWrite(int what)
{
	if (what&eSocketNotifier::Write && outbuf.size() )
	{
		queue_data &d = outbuf.front();
		int wr = ::write( fd[1], d.data+d.dataSent, d.len-d.dataSent );
		if (wr < 0)
			eDebug("[eConsoleAppContainer] write on fd=%d failed: %m", fd[1]);
		else
			d.dataSent += wr;
		if (d.dataSent == d.len)
		{
			outbuf.pop();
			delete [] d.data;
			if ( filefd[0] == -1 )
			/* emit */ dataSent(0);
		}
	}
	if ( !outbuf.size() )
	{
		if ( filefd[0] >= 0 )
		{
			char* buf = &buffer[0];
			int rsize = read(filefd[0], buf, buffer.size());
			if ( rsize > 0 )
				write(buf, rsize);
			else
			{
				close(filefd[0]);
				filefd[0] = -1;
				::close(fd[1]);
				eDebug("[eConsoleAppContainer] readFromFile done - closing stdin pipe");
				fd[1]=-1;
				dataSent(0);
				out->stop();
			}
		}
		else
			out->stop();
	}
}
