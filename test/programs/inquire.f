C     INQUIRE by unit and by file
      PROGRAM ASK
      LOGICAL L, M
      LOGICAL*1 THERE(2)
      INTEGER*2 N2
      INTEGER*8 N8, K8(3)
      CHARACTER*4 SHORT
      CHARACTER*12 NAME, WORDS(2)
      CHARACTER*30 LONG
      CALL SHOW('not connected', 10)
      CALL SHOW('standard input', 5)
      OPEN (10, FILE='first')
      CALL SHOW('new', 10)
      WRITE (10, '(A)') 'a'
      CALL SHOW('written', 10)
      REWIND 10
      CALL SHOW('rewound', 10)
      CLOSE (10)
      OPEN (10, FILE='first', STATUS='OLD', ACCESS='APPEND',
     &      BLANK='ZERO', ACTION='READ')
      CALL SHOW('appended', 10)
      CLOSE (10)
      OPEN (11, STATUS='SCRATCH', FORM='UNFORMATTED')
      CALL SHOW('scratch', 11)
      OPEN (12, FILE='second', ACCESS='DIRECT', RECL=24, ACTION='WRITE')
      WRITE (12, REC=7) 1
      CALL SHOW('direct', 12)
      OPEN (13, FILE='third', FORM='UNFORMATTED', RECL=100)
      WRITE (13) 1
      WRITE (13) 2
      BACKSPACE 13
      CALL SHOW('unformatted', 13)
C     by file
      NAME = 'second'
      INQUIRE (FILE=NAME, EXIST=L, OPENED=M, NUMBER=N, NAMED=THERE(2),
     &         NAME=LONG, DIRECT=SHORT, IOSTAT=I)
      PRINT *, L, M, N, THERE(2), LONG, SHORT, I
      INQUIRE (FILE='./second', NAME=LONG, NUMBER=N)
      PRINT *, N, LONG
      INQUIRE (FILE='none', EXIST=L, OPENED=M, NUMBER=N, NAME=LONG,
     &         ACCESS=WORDS(1), SEQUENTIAL=WORDS(2), RECL=K)
      PRINT *, L, M, N, LONG, WORDS, K
      INQUIRE (FILE='first', EXIST=L, OPENED=M)
      PRINT *, L, M
      INQUIRE (FILE=' ', EXIST=L)
      PRINT *, L
C     variables of other kinds and lengths, array elements
      INQUIRE (12, NEXTREC=N2, RECL=K8(2), FORM=SHORT, ACCESS=LONG,
     &         OPENED=THERE(1))
      PRINT *, N2, K8(2), SHORT, '|', LONG, THERE(1)
      INQUIRE (6, RECL=N8)
      PRINT *, N8
      INQUIRE (12, NAME=WORDS(2)(3:5))
      PRINT *, WORDS(2)
      INQUIRE (-3, EXIST=L, IOSTAT=I, ERR=10)
      PRINT *, L, I
   10 CLOSE (12, STATUS='DELETE')
      CLOSE (13, STATUS='DELETE')
      OPEN (10, FILE='first')
      CLOSE (10, STATUS='DELETE')
      INQUIRE (FILE='first', EXIST=L)
      PRINT *, L
      END

      SUBROUTINE SHOW(TITLE, IUNIT)
      CHARACTER*(*) TITLE
      LOGICAL THERE, OPEN, NAMED
      CHARACTER*12 NAME, C(9)
      NAME = '-'
      INQUIRE (UNIT=IUNIT, EXIST=THERE, OPENED=OPEN, NUMBER=N,
     &         NAMED=NAMED, NAME=NAME, ACCESS=C(1), SEQUENTIAL=C(2),
     &         DIRECT=C(3), FORM=C(4), FORMATTED=C(5),
     &         UNFORMATTED=C(6), RECL=K, NEXTREC=J, BLANK=C(7),
     &         ACTION=C(8), POSITION=C(9), IOSTAT=I)
      PRINT *, TITLE
      PRINT *, THERE, OPEN, N, NAMED, NAME, K, J, I
      PRINT '(1X, 3A)', C
      END
