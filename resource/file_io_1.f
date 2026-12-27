C     FILES: sequential and direct access, formatted and unformatted,
C     internal files, INQUIRE, positioning, and what ends in an error
      PROGRAM FILES
      INTEGER I, N, IOS, NUMBER, TOTAL
      REAL X, Y
      CHARACTER*10 NAME, LINE*40, FORMS*11
      LOGICAL OPENED
      DATA TOTAL /0/
C     sequential, formatted
      OPEN (UNIT = 10, STATUS = 'SCRATCH', FORM = 'FORMATTED')
      DO 10 I = 1, 5
10      WRITE (10, 20) I, 'ITEM', I * 1.5
20    FORMAT (I4, 1X, A10, F8.3)
      REWIND 10
      N = 0
30    READ (10, 20, END = 40) NUMBER, NAME, X
      N = N + 1
      TOTAL = TOTAL + NUMBER
      GO TO 30
40    PRINT *, 'READ', N, ' RECORDS, SUM', TOTAL
      BACKSPACE 10
      BACKSPACE 10
      READ (10, 20) NUMBER, NAME, X
      PRINT *, 'LAST RECORD ', NUMBER, ' ', NAME, X
      CLOSE (10)
C     sequential, unformatted: one READ may take less than a record
      OPEN (11, STATUS = 'SCRATCH', FORM = 'UNFORMATTED')
      WRITE (11) 1, 2.5, 'BINARY'
      WRITE (11) (I * I, I = 1, 4)
      REWIND (11)
      READ (11) I, X, NAME(1:6)
      READ (11) I, N
      PRINT *, 'UNFORMATTED ', NAME(1:6), X, N
      ENDFILE (11)
      CLOSE (11)
C     direct access: records in any order
      OPEN (12, STATUS = 'SCRATCH', ACCESS = 'DIRECT', RECL = 20,
     &      FORM = 'FORMATTED')
      DO 50 I = 5, 1, -1
50      WRITE (12, '(A, I5)', REC = I) 'RECORD', I * 100
      READ (12, '(A6, I5)', REC = 3) NAME, N
      PRINT *, 'DIRECT', N
      INQUIRE (12, OPENED = OPENED, NEXTREC = N, FORM = FORMS)
      PRINT *, 'INQUIRE', OPENED, N, ' ', FORMS
      CLOSE (12)
C     internal files turn numbers into text and back
      WRITE (LINE, '(I5, F8.2)') 77, 3.14159
      PRINT *, '[', LINE(1:15), ']'
      READ (LINE, *) I, Y
      PRINT *, I, Y
      LINE = '1, 2*7, , 4.5'
      READ (LINE, *) I, N, NUMBER, TOTAL, X
      PRINT *, 'LIST', I, N, NUMBER, TOTAL, X
C     errors: a label or a status instead of the end of the program
      LINE = 'ABC'
      READ (LINE, '(I3)', ERR = 60, IOSTAT = IOS) I
      PRINT *, 'NOT REACHED'
60    PRINT *, 'BAD INTEGER ', IOS .GT. 0
      OPEN (13, FILE = 'no/such/directory/file', STATUS = 'OLD',
     &      IOSTAT = IOS)
      PRINT *, 'NO SUCH FILE', IOS .NE. 0
      END
