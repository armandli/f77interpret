C     Direct access: formatted and unformatted records by number, padding,
C     formats that go on in the next records, errors, NEXTREC=
      PROGRAM DIRECT
      CHARACTER*8 C, D, E
      INTEGER A(3), B(3)
      REAL X
      LOGICAL L
      DATA A /1, -2, 3/
      LENGTH = 6
      OPEN (10, FILE='text', ACCESS='DIRECT', FORM='FORMATTED',
     &      RECL=2 * LENGTH)
      WRITE (10, '(A)', REC=3) 'third'
      WRITE (10, '(I5, F6.2)', REC=1) 42, 3.25
      WRITE (10, '(I3)', REC=5) A
      WRITE (10, '(A, /, T4, A)', REC=2) 'two', 'three'
      INQUIRE (10, NEXTREC=N)
      PRINT *, N
      WRITE (10, '(A, $)', REC=8) 'open'
      CLOSE (10)
      CALL SHOW(12, 8)
      OPEN (10, FILE='text', ACCESS='DIRECT', FORM='FORMATTED', RECL=12)
      READ (10, '(I5, F6.2)', REC=1) I, X
      PRINT *, I, X
      READ (10, '(I3)', REC=5) B
      PRINT *, B
      READ (10, '(A3, /, A)', REC=2) C, D
      INQUIRE (10, NEXTREC=N)
      PRINT *, C, D, N
C     fields at the end of a record
      E = '?'
      READ (10, '(A8, A8, A8)', REC=1, IOSTAT=I) C, D, E
      PRINT *, I, C, D, E
C     too long: the record is as before
      WRITE (10, '(A)', REC=1, IOSTAT=I) 'thirteen char'
      PRINT *, I
      CLOSE (10)
      CALL SHOW(12, 1)
      OPEN (10, FILE='text', ACCESS='DIRECT', FORM='FORMATTED', RECL=12)
      READ (10, '(I5)', REC=99, IOSTAT=I) N
      PRINT *, I
      CLOSE (10, STATUS='DELETE')
C     unformatted records
      OPEN (10, FILE='raw', ACCESS='DIRECT', RECL=16)
      WRITE (10, REC=2) A
      WRITE (10, REC=1) 'abc', .TRUE., (A(I), I = 2, 3)
      WRITE (10, REC=4)
      WRITE (10, REC=3) 2.5D0
      WRITE (10, REC=2, IOSTAT=I) A, A
      PRINT *, I
      CLOSE (10)
      OPEN (10, FILE='raw', ACCESS='DIRECT', RECL=16)
      READ (10, REC=2) B
      PRINT *, B
      READ (10, REC=1) C(1:3), L
      PRINT *, C(1:3), L
      INQUIRE (10, NEXTREC=N)
      PRINT *, N
      READ (10, REC=4) B
      PRINT *, B
      READ (10, REC=5, IOSTAT=I)
      PRINT *, I
      CLOSE (10)
C     statements that do not fit the unit
      OPEN (10, FILE='raw', ACCESS='DIRECT', RECL=16)
      READ (10, IOSTAT=I) N
      WRITE (10, '(I3)', REC=1, IOSTAT=J) N
      WRITE (10, REC=0, IOSTAT=K) N
      PRINT *, I, J, K
      REWIND (10, IOSTAT=I)
      BACKSPACE (10, IOSTAT=J)
      ENDFILE (10, IOSTAT=K)
      PRINT *, I, J, K
      OPEN (10, FILE='raw', ACCESS='DIRECT', RECL=8, IOSTAT=I)
      OPEN (11, FILE='new', ACCESS='DIRECT', IOSTAT=J)
      OPEN (11, FILE='new', ACCESS='DIRECT', RECL=0 * N, IOSTAT=K)
      PRINT *, I, J, K
      CLOSE (10)
C     the same bytes as other records
      OPEN (10, FILE='raw', ACCESS='DIRECT', RECL=4)
      DO 10 I = 13, 16
      READ (10, REC=I) N
   10 PRINT *, N
      CLOSE (10, STATUS='DELETE')
      WRITE (12, '(I3)', REC=1, IOSTAT=I) 1
      PRINT *, I
      CLOSE (12, STATUS='DELETE')
      END

C     The first n records of the file text, zero bytes as '.'
      SUBROUTINE SHOW(LENGTH, N)
      CHARACTER*12 C
      OPEN (20, FILE='text', ACCESS='DIRECT', RECL=LENGTH)
      DO 20 I = 1, N
      C = ' '
      READ (20, REC=I, ERR=30) C
      DO 10 J = 1, 12
   10 IF (C(J:J) .EQ. CHAR(0)) C(J:J) = '.'
   20 PRINT *, '[', C, ']'
   30 CLOSE (20)
      END
