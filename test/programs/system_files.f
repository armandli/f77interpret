C     Files, processes and what the system says of them; all names are in
C     the current directory
      PROGRAM SYSTM
      CHARACTER*80 C
      CHARACTER*1024 HERE, THIS
      CHARACTER*3 T
      INTEGER S(13), R(13)
      INTEGER*8 L(13), ADDR
      LOGICAL THERE
      INTEGER NSTAT, NLSTAT, NLINK, NSYMLN, NUNLIN, NGETCW, NCHDIR
      INTEGER NCHMOD, NUMASK, NSYSTE, NKILL, NSIGNA, MODE
      OPEN (10, FILE='one')
      WRITE (10, '(A)') 'text'
      CLOSE (10)
      CALL STAT('one', S, I)
      CALL STAT('one ', L, J)
      PRINT *, I, S(8), J, L(8), S(9) .EQ. L(9), NSTAT('one', S)
      PRINT *, ACCESS('one', ' '), ACCESS('one', 'rw'),
     &         ACCESS('one', 'q'), ACCESS('none', ' ')
      PRINT *, IERRNO()
      CALL GERROR(C)
      PRINT *, C
      CALL STAT('none', S, I)
      PRINT *, I, NLSTAT('none', S)
C     modes
      PRINT *, NCHMOD('one', '640'), MODE('one')
      PRINT *, NCHMOD('one', 'u=rwx,go-r+x'), MODE('one')
      PRINT *, NCHMOD('one', 'a=r'), MODE('one'), NCHMOD('one', 'z+r')
      CALL CHMOD('one', 'u+w', I)
      PRINT *, I, MODE('one')
      PRINT *, NCHMOD('none', '644'), NCHMOD('none', 'qq')
C     the mask, and back
      I = NUMASK(18)
      CALL UMASK(63, J)
      PRINT *, J
      OPEN (10, FILE='two')
      CLOSE (10)
      PRINT *, MODE('two'), NUMASK(I)
C     names
      CALL LINK('one', 'link', I)
      CALL SYMLNK('one', 'symlink', J)
      PRINT *, I, J, NLINK('one', 'link'), NSYMLN('one', 'link')
      CALL STAT('symlink', S)
      CALL LSTAT('symlink', R)
      PRINT *, S(8), S(4), R(8), S(2) .EQ. R(2)
      PRINT *, RENAME('link', 'other'), RENAME('link', 'other')
      CALL UNLINK('other', I)
      CALL UNLINK('symlink')
      INQUIRE (FILE='symlink', EXIST=THERE)
      PRINT *, I, NUNLIN('other'), THERE
C     directories
      I = NSYSTE('mkdir sub')
      CALL GETCWD(HERE)
      CALL CHDIR('sub', J)
      PRINT *, I, J, NGETCW(THIS)
      N = LEN_TRIM(HERE)
      PRINT *, THIS(1:N) .EQ. HERE(1:N), THIS(N + 1:N + 5)
      T = '???'
      PRINT *, NGETCW(T), T
      PRINT *, NCHDIR('..'), NCHDIR('none')
C     commands
      I = NSYSTE('exit 3')
      J = NSYSTE('exit 0')
      PRINT *, I, J
      CALL SYSTEM('rmdir sub', I)
      CALL EXECUTE_COMMAND_LINE('exit 4', EXITSTAT=I, CMDSTAT=J)
      PRINT *, I, J
      C = 'unchanged'
      CALL EXECUTE_COMMAND_LINE('exit 127', CMDSTAT=J, CMDMSG=C)
      PRINT *, J, C
      CALL EXECUTE_COMMAND_LINE('cat one > two', .TRUE.)
      OPEN (10, FILE='two')
      READ (10, '(A)') C
      PRINT *, C
C     what a program has written is there for a command
      WRITE (10, '(A)') 'more'
      CALL FLUSH(10)
      CALL SYSTEM('cat two > three')
      CLOSE (10)
      CALL STAT('three', S)
      PRINT *, S(8)
C     this process
      PRINT *, GETPID() .GT. 0, NKILL(GETPID(), 0), GETUID() .GE. 0,
     &         GETGID() .GE. 0
      CALL KILL(GETPID(), 0, I)
      PRINT *, I, NSIGNA(1000, 1)
      PRINT *, NSIGNA(30, 1), NSIGNA(30, 0), NSIGNA(30, 0)
      CALL SIGNAL(30, 0, I)
      CALL ALARM(1000, 0, J)
      CALL ALARM(0, 0, K)
      PRINT *, I, J, K .GT. 990
      CALL SLEEP(0)
      CALL SLEEP(-5)
C     memory
      ADDR = MALLOC(100)
      PRINT *, ADDR .NE. 0
      CALL FREE(ADDR)
      END
      INTEGER FUNCTION MODE(NAME)
      CHARACTER*(*) NAME
      INTEGER S(13)
      CALL STAT(NAME, S)
      MODE = IAND(S(3), 511)
      END
C     the functions: a name is one or the other in a unit
      INTEGER FUNCTION NSTAT(NAME, S)
      CHARACTER*(*) NAME
      INTEGER S(13)
      NSTAT = STAT(NAME, S)
      END
      INTEGER FUNCTION NLSTAT(NAME, S)
      CHARACTER*(*) NAME
      INTEGER S(13)
      NLSTAT = LSTAT(NAME, S)
      END
      INTEGER FUNCTION NLINK(A, B)
      CHARACTER*(*) A, B
      NLINK = LINK(A, B)
      END
      INTEGER FUNCTION NSYMLN(A, B)
      CHARACTER*(*) A, B
      NSYMLN = SYMLNK(A, B)
      END
      INTEGER FUNCTION NUNLIN(A)
      CHARACTER*(*) A
      NUNLIN = UNLINK(A)
      END
      INTEGER FUNCTION NGETCW(A)
      CHARACTER*(*) A
      NGETCW = GETCWD(A)
      END
      INTEGER FUNCTION NCHDIR(A)
      CHARACTER*(*) A
      NCHDIR = CHDIR(A)
      END
      INTEGER FUNCTION NCHMOD(A, B)
      CHARACTER*(*) A, B
      NCHMOD = CHMOD(A, B)
      END
      INTEGER FUNCTION NUMASK(I)
      NUMASK = UMASK(I)
      END
      INTEGER FUNCTION NSYSTE(A)
      CHARACTER*(*) A
      NSYSTE = SYSTEM(A)
      END
      INTEGER FUNCTION NKILL(I, J)
      NKILL = KILL(I, J)
      END
      INTEGER FUNCTION NSIGNA(I, J)
      NSIGNA = SIGNAL(I, J)
      END
